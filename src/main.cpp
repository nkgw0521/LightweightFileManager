#include <QApplication>
#include <QAbstractNativeEventFilter>
#include <QDateTime>
#include <QDir>
#include <QFileInfo>
#include <QFileIconProvider>
#include <QFileDialog>
#include <QFile>
#include <QHeaderView>
#include <QLabel>
#include <QLineEdit>
#include <QMainWindow>
#include <QMessageBox>
#include <QSplitter>
#include <QTabBar>
#include <QTableWidget>
#include <QToolBar>
#include <QVBoxLayout>
#include <QWidget>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QPushButton>
#include <QMenu>
#include <QMenuBar>
#include <QHBoxLayout>
#include <QAbstractItemView>
#include <QLocale>
#include <QCollator>
#include <QStatusBar>
#include <QStackedWidget>
#include <QToolButton>
#include <QStyle>
#include <QSettings>
#include <QInputDialog>
#include <QCloseEvent>
#include <QSignalBlocker>
#include <QTimer>
#include <QDesktopServices>
#include <QUrl>
#include <QMimeData>
#include <QClipboard>
#include <QShortcut>
#include <QKeySequence>
#include <QSet>
#include <QPainter>
#include <QPainterPath>
#include <QPixmap>
#include <QProcess>
#include <QStandardPaths>
#include <QIcon>
#include <QColor>
#include <QtEndian>
#include <QPen>
#include <QRectF>
#include <QFont>
#include <QSizePolicy>
#include <QEvent>
#include <QDrag>
#include <QMouseEvent>
#include <QKeyEvent>
#include <QDragEnterEvent>
#include <QDropEvent>
#include <QDragMoveEvent>
#include <QRegularExpression>
#include <QContextMenuEvent>
#include <QSvgRenderer>
#include <QScrollArea>
#include <QFutureWatcher>
#include <QtConcurrent/QtConcurrentRun>
#include <functional>
#include <algorithm>
#include <memory>
#include <vector>
#include <rust/cxx.h>
#include "fm-core/src/lib.rs.h"

#if defined(_WIN32)
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <shellapi.h>
#include <shlobj.h>
#include <shobjidl.h>
#include <wrl/client.h>
#endif

namespace {
QString rustString(const rust::String& value) {
    return QString::fromUtf8(value.data(), static_cast<qsizetype>(value.size()));
}

QString resolvePathInput(QString input) {
    input = input.trimmed();
#if defined(Q_OS_WIN)
    if (input.startsWith(QStringLiteral("shell:"), Qt::CaseInsensitive)) {
        const auto alias = input.mid(6).trimmed().toLower();
        const KNOWNFOLDERID* folder = nullptr;
        if (alias == "sendto") folder = &FOLDERID_SendTo;
        else if (alias == "desktop" || alias == "desktopfolder") folder = &FOLDERID_Desktop;
        else if (alias == "personal" || alias == "my documents") folder = &FOLDERID_Documents;
        else if (alias == "downloads") folder = &FOLDERID_Downloads;
        else if (alias == "startup") folder = &FOLDERID_Startup;
        else if (alias == "programs") folder = &FOLDERID_Programs;
        else if (alias == "appdata") folder = &FOLDERID_RoamingAppData;
        if (folder) {
            PWSTR resolved = nullptr;
            if (SUCCEEDED(SHGetKnownFolderPath(*folder, 0, nullptr, &resolved)) && resolved) {
                const auto result = QString::fromWCharArray(resolved);
                CoTaskMemFree(resolved);
                return result;
            }
        }
    }
    const auto wideInput = input.toStdWString();
    const auto required = ExpandEnvironmentStringsW(wideInput.c_str(), nullptr, 0);
    if (required > 1) {
        std::wstring expanded(static_cast<size_t>(required), L'\0');
        const auto written = ExpandEnvironmentStringsW(wideInput.c_str(), expanded.data(), required);
        if (written > 0 && written <= required) {
            expanded.resize(written - 1);
            return QString::fromStdWString(expanded);
        }
    }
#endif
    return input;
}

QString shortcutTargetPath(const QString& shortcutPath) {
#if defined(Q_OS_WIN)
    const auto initialized = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
    const auto shouldUninitialize = SUCCEEDED(initialized);
    IShellLinkW* shellLink = nullptr;
    QString target;
    if (SUCCEEDED(CoCreateInstance(CLSID_ShellLink, nullptr, CLSCTX_INPROC_SERVER,
                                  IID_IShellLinkW, reinterpret_cast<void**>(&shellLink)))) {
        IPersistFile* persistFile = nullptr;
        if (SUCCEEDED(shellLink->QueryInterface(IID_IPersistFile, reinterpret_cast<void**>(&persistFile)))) {
            if (SUCCEEDED(persistFile->Load(reinterpret_cast<LPCOLESTR>(shortcutPath.utf16()), STGM_READ))) {
                wchar_t path[MAX_PATH]{};
                if (SUCCEEDED(shellLink->GetPath(path, MAX_PATH, nullptr, SLGP_RAWPATH)))
                    target = QString::fromWCharArray(path);
            }
            persistFile->Release();
        }
        shellLink->Release();
    }
    if (shouldUninitialize) CoUninitialize();
    return target;
#else
    Q_UNUSED(shortcutPath);
    return {};
#endif
}

#if defined(Q_OS_WIN)
class ShellMenuEventFilter final : public QAbstractNativeEventFilter {
public:
    explicit ShellMenuEventFilter(IContextMenu* contextMenu) {
        contextMenu->QueryInterface(IID_PPV_ARGS(&m_context2));
        contextMenu->QueryInterface(IID_PPV_ARGS(&m_context3));
    }

    bool nativeEventFilter(const QByteArray& eventType, void* message, qintptr* result) override {
        if (eventType != "windows_generic_MSG" || (!m_context2 && !m_context3)) return false;
        const auto* msg = static_cast<const MSG*>(message);
        switch (msg->message) {
        case WM_INITMENUPOPUP:
        case WM_DRAWITEM:
        case WM_MEASUREITEM:
        case WM_MENUCHAR:
            if (m_context3 && SUCCEEDED(m_context3->HandleMenuMsg2(msg->message, msg->wParam, msg->lParam,
                                                                     reinterpret_cast<LRESULT*>(result)))) return true;
            if (m_context2 && SUCCEEDED(m_context2->HandleMenuMsg(msg->message, msg->wParam, msg->lParam))) return true;
            break;
        default:
            break;
        }
        return false;
    }

private:
    Microsoft::WRL::ComPtr<IContextMenu2> m_context2;
    Microsoft::WRL::ComPtr<IContextMenu3> m_context3;
};

bool showNativeShellContextMenu(const QStringList& paths, HWND owner, const QPoint& screenPosition, QString* failureReason) {
    const auto fail = [failureReason](const QString& message) {
        if (failureReason) *failureReason = message;
        return false;
    };
    if (paths.isEmpty()) return false;
    const auto comResult = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
    struct ComApartmentGuard {
        bool active;
        ~ComApartmentGuard() { if (active) CoUninitialize(); }
    } apartment{SUCCEEDED(comResult)};
    if (FAILED(comResult) && comResult != RPC_E_CHANGED_MODE)
        return fail(QStringLiteral("CoInitializeEx: 0x%1").arg(static_cast<quint32>(comResult), 8, 16, QLatin1Char('0')));

    using PidlPtr = std::unique_ptr<ITEMIDLIST, decltype(&CoTaskMemFree)>;
    std::vector<PidlPtr> absolutePidls;
    absolutePidls.reserve(static_cast<size_t>(paths.size()));
    for (const auto& path : paths) {
        PIDLIST_ABSOLUTE pidl = nullptr;
        SFGAOF attributes = 0;
        const auto nativePath = QDir::toNativeSeparators(path).toStdWString();
        const auto parseResult = SHParseDisplayName(nativePath.c_str(), nullptr, &pidl, 0, &attributes);
        if (FAILED(parseResult))
            return fail(QStringLiteral("SHParseDisplayName: 0x%1").arg(static_cast<quint32>(parseResult), 8, 16, QLatin1Char('0')));
        absolutePidls.emplace_back(reinterpret_cast<ITEMIDLIST*>(pidl), CoTaskMemFree);
    }

    PidlPtr parentPidl(reinterpret_cast<ITEMIDLIST*>(ILCloneFull(reinterpret_cast<PCUIDLIST_RELATIVE>(absolutePidls.front().get()))), CoTaskMemFree);
    if (!parentPidl || !ILRemoveLastID(parentPidl.get())) return fail(QStringLiteral("Could not create parent PIDL"));
    std::vector<PCUITEMID_CHILD> childPidls;
    childPidls.reserve(absolutePidls.size());
    for (const auto& pidl : absolutePidls) {
        PidlPtr currentParent(reinterpret_cast<ITEMIDLIST*>(ILCloneFull(reinterpret_cast<PCUIDLIST_RELATIVE>(pidl.get()))), CoTaskMemFree);
        if (!currentParent || !ILRemoveLastID(currentParent.get()) || !ILIsEqual(parentPidl.get(), currentParent.get()))
            return fail(QStringLiteral("Selected items do not share a Shell parent"));
        childPidls.push_back(ILFindLastID(pidl.get()));
    }

    Microsoft::WRL::ComPtr<IShellFolder> desktopFolder;
    Microsoft::WRL::ComPtr<IShellFolder> parentFolder;
    auto result = SHGetDesktopFolder(desktopFolder.GetAddressOf());
    if (FAILED(result)) return fail(QStringLiteral("SHGetDesktopFolder: 0x%1").arg(static_cast<quint32>(result), 8, 16, QLatin1Char('0')));
    result = desktopFolder->BindToObject(parentPidl.get(), nullptr, IID_PPV_ARGS(parentFolder.GetAddressOf()));
    if (FAILED(result)) return fail(QStringLiteral("BindToObject: 0x%1").arg(static_cast<quint32>(result), 8, 16, QLatin1Char('0')));
    Microsoft::WRL::ComPtr<IContextMenu> contextMenu;
    result = parentFolder->GetUIObjectOf(owner, static_cast<UINT>(childPidls.size()), childPidls.data(),
                                         IID_IContextMenu, nullptr, reinterpret_cast<void**>(contextMenu.GetAddressOf()));
    if (FAILED(result)) return fail(QStringLiteral("GetUIObjectOf: 0x%1").arg(static_cast<quint32>(result), 8, 16, QLatin1Char('0')));

    HMENU menu = CreatePopupMenu();
    if (!menu) return fail(QStringLiteral("CreatePopupMenu failed"));
    result = contextMenu->QueryContextMenu(menu, 0, 1, 0x7fff, CMF_NORMAL);
    bool displayed = false;
    if (SUCCEEDED(result) && HRESULT_CODE(result) > 0) {
        ShellMenuEventFilter eventFilter(contextMenu.Get());
        QCoreApplication::instance()->installNativeEventFilter(&eventFilter);
        const auto command = TrackPopupMenuEx(menu, TPM_RETURNCMD | TPM_RIGHTBUTTON,
                                               screenPosition.x(), screenPosition.y(), owner, nullptr);
        QCoreApplication::instance()->removeNativeEventFilter(&eventFilter);
        displayed = true;
        if (command != 0) {
            CMINVOKECOMMANDINFOEX commandInfo{};
            commandInfo.cbSize = sizeof(commandInfo);
            commandInfo.fMask = CMIC_MASK_UNICODE;
            commandInfo.hwnd = owner;
            commandInfo.lpVerb = MAKEINTRESOURCEA(command - 1);
            commandInfo.lpVerbW = MAKEINTRESOURCEW(command - 1);
            commandInfo.nShow = SW_SHOWNORMAL;
            contextMenu->InvokeCommand(reinterpret_cast<LPCMINVOKECOMMANDINFO>(&commandInfo));
        }
    } else if (FAILED(result)) {
        if (failureReason) *failureReason = QStringLiteral("QueryContextMenu: 0x%1").arg(static_cast<quint32>(result), 8, 16, QLatin1Char('0'));
    } else if (failureReason) {
        *failureReason = QStringLiteral("QueryContextMenu returned no items (0x%1)").arg(static_cast<quint32>(result), 8, 16, QLatin1Char('0'));
    }
    DestroyMenu(menu);
    return displayed;
}
#endif

QString coreCreateDirectory(const QString& path) {
    const auto utf8 = path.toUtf8().toStdString();
    return rustString(create_directory(rust::Str(utf8.data(), utf8.size())));
}

QString coreRenamePath(const QString& from, const QString& to) {
    const auto fromUtf8 = from.toUtf8().toStdString();
    const auto toUtf8 = to.toUtf8().toStdString();
    return rustString(rename_path(rust::Str(fromUtf8.data(), fromUtf8.size()),
                                  rust::Str(toUtf8.data(), toUtf8.size())));
}

QString coreRemovePath(const QString& path) {
    const auto utf8 = path.toUtf8().toStdString();
    return rustString(remove_path(rust::Str(utf8.data(), utf8.size())));
}

QString coreCopyPath(const QString& from, const QString& to) {
    const auto fromUtf8 = from.toUtf8().toStdString();
    const auto toUtf8 = to.toUtf8().toStdString();
    return rustString(copy_path(rust::Str(fromUtf8.data(), fromUtf8.size()),
                                rust::Str(toUtf8.data(), toUtf8.size())));
}

QString coreCopyPathReplace(const QString& from, const QString& to) {
    const auto fromUtf8 = from.toUtf8().toStdString();
    const auto toUtf8 = to.toUtf8().toStdString();
    return rustString(copy_path_replace(rust::Str(fromUtf8.data(), fromUtf8.size()),
                                        rust::Str(toUtf8.data(), toUtf8.size())));
}

QString coreMovePath(const QString& from, const QString& to) {
    const auto fromUtf8 = from.toUtf8().toStdString();
    const auto toUtf8 = to.toUtf8().toStdString();
    return rustString(move_path(rust::Str(fromUtf8.data(), fromUtf8.size()),
                                rust::Str(toUtf8.data(), toUtf8.size())));
}

QIcon applicationIcon() {
    QSvgRenderer renderer(QStringLiteral(":/icons/src/app-icon.svg"));
    QPixmap pixmap(128, 128);
    pixmap.fill(Qt::transparent);
    QPainter painter(&pixmap);
    renderer.render(&painter);
    return QIcon(pixmap);
}

QIcon fileItemIcon(bool directory) {
    QPixmap pixmap(20, 20);
    pixmap.fill(Qt::transparent);
    QPainter painter(&pixmap);
    painter.setRenderHint(QPainter::Antialiasing);
    if (directory) {
        QPainterPath folder;
        folder.moveTo(2, 5);
        folder.lineTo(8, 5);
        folder.lineTo(10, 8);
        folder.lineTo(18, 8);
        folder.lineTo(17, 17);
        folder.lineTo(2, 17);
        folder.closeSubpath();
        painter.fillPath(folder, QColor("#f3bd58"));
        painter.setPen(QPen(QColor("#ffe0a0"), 1));
        painter.drawLine(QPointF(3, 9), QPointF(17, 9));
    } else {
        QPainterPath document;
        document.moveTo(5, 2);
        document.lineTo(12, 2);
        document.lineTo(16, 6);
        document.lineTo(16, 18);
        document.lineTo(5, 18);
        document.closeSubpath();
        painter.fillPath(document, QColor("#8294ab"));
        painter.setPen(QPen(QColor("#dbe4ef"), 1));
        painter.drawLine(QPointF(8, 10), QPointF(13, 10));
        painter.drawLine(QPointF(8, 13), QPointF(13, 13));
    }
    return QIcon(pixmap);
}

QString terminalActionText() {
#if defined(Q_OS_WIN)
    return QObject::tr("ターミナルを開く");
#else
    return QObject::tr("端末を開く");
#endif
}

QIcon toolbarIcon(const QString& glyph) {
    QPixmap pixmap(28, 28);
    pixmap.fill(Qt::transparent);
    QPainter painter(&pixmap);
    painter.setRenderHint(QPainter::Antialiasing);
    QPen pen(QColor("#d6e7ff"), 2.4, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin);
    painter.setPen(pen);
    painter.setBrush(Qt::NoBrush);
    if (glyph == QStringLiteral("back")) {
        painter.drawLine(QPointF(21, 14), QPointF(7, 14));
        painter.drawLine(QPointF(7, 14), QPointF(14, 7));
        painter.drawLine(QPointF(7, 14), QPointF(14, 21));
    } else if (glyph == QStringLiteral("forward")) {
        painter.drawLine(QPointF(7, 14), QPointF(21, 14));
        painter.drawLine(QPointF(21, 14), QPointF(14, 7));
        painter.drawLine(QPointF(21, 14), QPointF(14, 21));
    } else if (glyph == QStringLiteral("up")) {
        painter.drawLine(QPointF(14, 21), QPointF(14, 7));
        painter.drawLine(QPointF(14, 7), QPointF(7, 14));
        painter.drawLine(QPointF(14, 7), QPointF(21, 14));
        painter.drawLine(QPointF(7, 22), QPointF(21, 22));
    } else if (glyph == QStringLiteral("refresh")) {
        painter.drawArc(QRectF(5, 5, 18, 18), 40 * 16, 285 * 16);
        painter.drawLine(QPointF(21, 7), QPointF(21, 13));
        painter.drawLine(QPointF(21, 7), QPointF(15, 7));
    }
    return QIcon(pixmap);
}

QIcon terminalIcon() {
    QPixmap pixmap(24, 24);
    pixmap.fill(Qt::transparent);
    QPainter painter(&pixmap);
    painter.setRenderHint(QPainter::Antialiasing);
    painter.setPen(QPen(QColor("#9fc0ff"), 1.6));
    painter.setBrush(QColor("#24384f"));
    painter.drawRoundedRect(QRectF(2, 3, 20, 17), 3, 3);
    painter.drawLine(QPointF(6, 8), QPointF(9, 11));
    painter.drawLine(QPointF(9, 11), QPointF(6, 14));
    painter.drawLine(QPointF(11, 15), QPointF(16, 15));
    return QIcon(pixmap);
}

QIcon explorerIcon() {
    QPixmap pixmap(28, 28);
    pixmap.fill(Qt::transparent);
    QPainter painter(&pixmap);
    painter.setRenderHint(QPainter::Antialiasing);
    painter.setPen(QPen(QColor("#9fc0ff"), 1.7));
    painter.setBrush(QColor("#24384f"));
    painter.drawRoundedRect(QRectF(2, 3, 24, 22), 3, 3);
    painter.setPen(Qt::NoPen);
    painter.setBrush(QColor("#f3bd58"));
    QPainterPath folder;
    folder.moveTo(6, 12);
    folder.lineTo(12, 12);
    folder.lineTo(14, 14);
    folder.lineTo(23, 14);
    folder.lineTo(22, 21);
    folder.lineTo(6, 21);
    folder.closeSubpath();
    painter.drawPath(folder);
    return QIcon(pixmap);
}

QIcon workspaceTabIcon(const QString& glyph) {
    QPixmap pixmap(24, 24);
    pixmap.fill(Qt::transparent);
    QPainter painter(&pixmap);
    painter.setRenderHint(QPainter::Antialiasing);
    painter.setPen(QColor("#9fc0ff"));
    painter.setFont(QFont(QStringLiteral("Segoe UI Symbol"), 15));
    painter.drawText(pixmap.rect(), Qt::AlignCenter, glyph);
    return QIcon(pixmap);
}

QIcon splitIndicatorIcon(int paneCount) {
    QPixmap pixmap(28, 24);
    pixmap.fill(Qt::transparent);
    QPainter painter(&pixmap);
    painter.setRenderHint(QPainter::Antialiasing);
    painter.setPen(QPen(QColor("#9fc0ff"), 1.8));
    painter.setBrush(QColor("#24384f"));
    painter.drawRoundedRect(QRectF(2, 2, 24, 20), 3, 3);
    if (paneCount > 1) painter.drawLine(QPointF(14, 4), QPointF(14, 20));
    return QIcon(pixmap);
}

class FileTableWidget final : public QTableWidget {
public:
    using QTableWidget::QTableWidget;
    std::function<QStringList()> selectedFilePaths;
    std::function<void(const QList<QUrl>&, const QPoint&)> filesDropped;
    std::function<void()> openSelected;
    std::function<void()> deleteSelected;

protected:
    void keyPressEvent(QKeyEvent* event) override {
        if ((event->key() == Qt::Key_Return || event->key() == Qt::Key_Enter) && openSelected) {
            openSelected();
            event->accept();
            return;
        }
        if (event->key() == Qt::Key_Delete && deleteSelected) {
            deleteSelected();
            event->accept();
            return;
        }
        QTableWidget::keyPressEvent(event);
    }

    void startDrag(Qt::DropActions) override {
        if (!selectedFilePaths) return;
        const auto paths = selectedFilePaths();
        if (paths.isEmpty()) return;
        auto* mimeData = new QMimeData;
        QList<QUrl> urls;
        for (const auto& path : paths) urls.append(QUrl::fromLocalFile(path));
        mimeData->setUrls(urls);
#if defined(Q_OS_WIN)
        // Some Windows applications inspect plain text instead of CF_HDROP.
        // Supply native paths there as well as the URL list used by Qt/Explorer.
        QStringList nativePaths;
        nativePaths.reserve(paths.size());
        for (const auto& path : paths) nativePaths.append(QDir::toNativeSeparators(path));
        mimeData->setText(nativePaths.join(QStringLiteral("\r\n")));
        QByteArray effect(sizeof(quint32), Qt::Uninitialized);
        qToLittleEndian<quint32>(1, reinterpret_cast<uchar*>(effect.data()));
        mimeData->setData(QStringLiteral("Preferred DropEffect"), effect);
#endif
        QDrag drag(this);
        drag.setMimeData(mimeData);
        drag.exec(Qt::CopyAction | Qt::MoveAction, Qt::CopyAction);
    }

    void dragEnterEvent(QDragEnterEvent* event) override {
        if (event->mimeData()->hasUrls()) event->acceptProposedAction();
        else QTableWidget::dragEnterEvent(event);
    }

    void dragMoveEvent(QDragMoveEvent* event) override {
        if (event->mimeData()->hasUrls()) event->acceptProposedAction();
        else QTableWidget::dragMoveEvent(event);
    }

    void dropEvent(QDropEvent* event) override {
        if (event->mimeData()->hasUrls() && filesDropped) {
            filesDropped(event->mimeData()->urls(), event->position().toPoint());
            event->setDropAction(Qt::CopyAction);
            event->accept();
        } else QTableWidget::dropEvent(event);
    }
};

class FilePane final : public QWidget {
public:
    FilePane(const QString& startPath, const QStringList& savedPaths, const QStringList& savedLockedPaths, const QStringList& savedFilters, int selectedTab,
             std::function<void()> onChanged, QWidget* parent = nullptr)
        : QWidget(parent), m_path(startPath), m_onChanged(std::move(onChanged)) {
        setObjectName("filePane");
        auto* layout = new QVBoxLayout(this);
        layout->setContentsMargins(0, 0, 0, 0);
        layout->setSpacing(0);
        m_tabs = new QTabBar(this);
        m_tabs->setExpanding(false);
        m_tabs->setTabsClosable(true);
        m_tabs->setMovable(true);
        m_tabs->setContextMenuPolicy(Qt::CustomContextMenu);
        auto* tabRow = new QHBoxLayout;
        tabRow->setContentsMargins(6, 2, 6, 2);
        tabRow->setSpacing(4);
        tabRow->addWidget(m_tabs, 1);
        auto* addTabButton = new QToolButton(this);
        addTabButton->setText("＋");
        addTabButton->setToolTip(tr("場所タブを追加"));
        addTabButton->setFixedSize(26, 24);
        tabRow->addWidget(addTabButton);
        layout->addLayout(tabRow);

        auto* pathBar = new QLineEdit(this);
        m_pathBar = pathBar;
        pathBar->setText(QDir::toNativeSeparators(m_path));
        pathBar->setClearButtonEnabled(true);
        pathBar->setPlaceholderText(tr("フォルダーのパス"));
        auto* locationRow = new QHBoxLayout;
        locationRow->setContentsMargins(0, 0, 0, 0);
        locationRow->setSpacing(6);
        locationRow->addWidget(pathBar, 1);
        auto* filterLabel = new QLabel(tr("フィルター"), this);
        locationRow->addWidget(filterLabel);
        m_filterBar = new QLineEdit(this);
        m_filterBar->setPlaceholderText(tr("正規表現"));
        m_filterBar->setClearButtonEnabled(true);
        m_filterBar->setMaximumWidth(180);
        m_filterBar->setMinimumWidth(110);
        m_filterBar->setToolTip(tr("正規表現でファイル名を絞り込み"));
        locationRow->addWidget(m_filterBar);
        layout->addLayout(locationRow);

        m_table = new FileTableWidget(0, 4, this);
        m_table->setHorizontalHeaderLabels({tr("名前"), tr("拡張子"), tr("更新日時"), tr("サイズ")});
        m_table->setSelectionBehavior(QAbstractItemView::SelectRows);
        m_table->setSelectionMode(QAbstractItemView::ExtendedSelection);
        m_table->setAlternatingRowColors(true);
        m_table->setEditTriggers(QAbstractItemView::NoEditTriggers);
        m_table->setShowGrid(false);
        m_table->setFocusPolicy(Qt::StrongFocus);
        m_table->setContextMenuPolicy(Qt::CustomContextMenu);
        m_table->setDragEnabled(true);
        m_table->setAcceptDrops(true);
        m_table->setDropIndicatorShown(true);
        m_table->setDragDropMode(QAbstractItemView::DragDrop);
        m_table->setDefaultDropAction(Qt::CopyAction);
        m_table->installEventFilter(this);
        m_table->viewport()->installEventFilter(this);
        pathBar->installEventFilter(this);
        m_table->verticalHeader()->hide();
        m_table->setSortingEnabled(false);
        m_table->horizontalHeader()->setSectionsClickable(true);
        m_table->horizontalHeader()->setSectionResizeMode(QHeaderView::Interactive);
        m_table->horizontalHeader()->setStyleSheet("QHeaderView { background-color: #1d242e; }");
        m_table->horizontalHeader()->viewport()->setStyleSheet("background-color: #1d242e;");
        m_table->horizontalHeader()->resizeSection(0, 360);
        m_table->horizontalHeader()->resizeSection(1, 90);
        m_table->horizontalHeader()->resizeSection(2, 150);
        m_table->horizontalHeader()->resizeSection(3, 100);
        m_table->horizontalHeader()->setSortIndicatorShown(true);
        connect(m_table->horizontalHeader(), &QHeaderView::sectionClicked, this, [this](int column) {
            if (column == m_sortColumn) m_sortOrder = m_sortOrder == Qt::AscendingOrder ? Qt::DescendingOrder : Qt::AscendingOrder;
            else { m_sortColumn = column; m_sortOrder = Qt::AscendingOrder; }
            m_table->horizontalHeader()->setSortIndicator(m_sortColumn, m_sortOrder);
            sortRows();
        });
        layout->addWidget(m_table, 1);
        m_tabs->installEventFilter(this);
        addTabButton->installEventFilter(this);
        m_filterBar->installEventFilter(this);
        m_table->selectedFilePaths = [this] { return selectedPaths(); };
        m_table->filesDropped = [this](const QList<QUrl>& urls, const QPoint& point) { dropUrls(urls, point); };
        m_table->openSelected = [this] { openSelection(); };
        m_table->deleteSelected = [this] { deleteSelection(); };

        connect(pathBar, &QLineEdit::returnPressed, this, [this, pathBar] {
            activate();
            setPath(pathBar->text());
        });
        connect(addTabButton, &QToolButton::clicked, this, [this] {
            addLocationTab(m_path, QString{}, true);
            notifyChanged();
        });
        connect(m_tabs, &QTabBar::tabCloseRequested, this, [this](int index) {
            if (isTabLocked(index)) return;
            if (m_tabs->count() > 1) {
                removeLockedTabIndex(index);
                if (index < m_tabFilters.size()) m_tabFilters.removeAt(index);
                m_tabs->removeTab(index);
                if (m_tabs->count() > 0) m_tabs->setCurrentIndex(qMin(index, m_tabs->count() - 1));
                notifyChanged();
            }
        });
        connect(m_tabs, &QTabBar::customContextMenuRequested, this, [this](const QPoint& position) {
            const auto index = m_tabs->tabAt(position);
            if (index < 0) return;
            QMenu menu(m_tabs);
            auto* toggleLock = menu.addAction(isTabLocked(index) ? tr("タブのロックを解除") : tr("タブをロック"));
            if (menu.exec(m_tabs->mapToGlobal(position)) != toggleLock) return;
            if (isTabLocked(index)) m_lockedTabs.remove(index);
            else m_lockedTabs.insert(index);
            normalizeLockedTabs();
            updateTabLabel(index);
            notifyChanged();
        });
        connect(m_tabs, &QTabBar::tabMoved, this, [this](int from, int to) {
            if (from < m_tabFilters.size() && to < m_tabFilters.size()) m_tabFilters.move(from, to);
            moveLockedTabIndex(from, to);
            normalizeLockedTabs();
        });
        connect(m_tabs, &QTabBar::currentChanged, this, [this](int index) {
            const auto destination = m_tabs->tabData(index).toString();
            if (!destination.isEmpty()) {
                {
                    const QSignalBlocker blocker(m_filterBar);
                    m_filterBar->setText(m_tabFilters.value(index));
                }
                m_table->clearSelection();
                m_path = destination;
                m_pathBar->setText(QDir::toNativeSeparators(m_path));
                refresh();
                recordHistory(m_path);
                activate();
                notifyChanged();
            }
        });
        connect(m_table, &QTableWidget::cellClicked, this, [this] { activate(); });
        connect(m_table, &QTableWidget::cellDoubleClicked, this, [this, pathBar](int row, int) {
            const auto* item = m_table->item(row, 0);
            if (!item) return;
            openPath(item->data(Qt::UserRole).toString());
            pathBar->setText(QDir::toNativeSeparators(m_path));
            // Opening a directory refreshes the table asynchronously. Keep keyboard
            // commands (especially Delete) directed at the file list afterward.
            m_table->setFocus(Qt::MouseFocusReason);
        });
        connect(m_table, &QWidget::customContextMenuRequested, this, [this](const QPoint& position) {
            const auto requestShellMenu = m_shiftContextMenuEvent;
            m_shiftContextMenuEvent = false;
            showContextMenu(position, requestShellMenu);
        });
        connect(m_filterBar, &QLineEdit::textChanged, this, [this](const QString& text) {
            const auto current = m_tabs->currentIndex();
            if (current >= 0 && current < m_tabFilters.size()) m_tabFilters[current] = text;
            applyFilter();
            notifyChanged();
        });
        addShortcut(QKeySequence::Copy, [this] { copySelection(false); });
        addShortcut(QKeySequence::Cut, [this] { copySelection(true); });
        addShortcut(QKeySequence(QStringLiteral("Ctrl+Shift+C")), [this] { copySelectedPaths(); });
        addShortcut(QKeySequence::Paste, [this] { pasteClipboard(); });
        addShortcut(QKeySequence::Delete, [this] { deleteSelection(); });
        addShortcut(QKeySequence(Qt::Key_F2), [this] { renameSelection(); });
        addShortcut(QKeySequence(QStringLiteral("Ctrl+Shift+N")), [this] { createFolder(); });
        addShortcut(QKeySequence(Qt::Key_Backspace), [this] { goUp(); });
        addShortcut(QKeySequence(Qt::Key_Home), [this] { selectBoundaryRow(false); });
        addShortcut(QKeySequence(Qt::Key_End), [this] { selectBoundaryRow(true); });

        {
            const QSignalBlocker blocker(m_tabs);
            for (int i = 0; i < savedPaths.size(); ++i) {
                const auto clean = QDir::cleanPath(savedPaths.at(i));
                if (QFileInfo(clean).isDir()) addLocationTab(clean, savedFilters.value(i), true);
            }
            if (m_tabs->count() == 0) addLocationTab(startPath);
            m_tabs->setCurrentIndex(qBound(0, selectedTab, m_tabs->count() - 1));
            for (const auto& value : savedLockedPaths) {
                if (value.startsWith('@')) {
                    bool ok = false;
                    const auto index = value.mid(1).toInt(&ok);
                    if (ok && index >= 0 && index < m_tabs->count()) m_lockedTabs.insert(index);
                } else {
                    for (int i = 0; i < m_tabs->count(); ++i)
                        if (m_tabs->tabData(i).toString() == QDir::cleanPath(value)) m_lockedTabs.insert(i);
                }
            }
            for (int i = 0; i < m_tabs->count(); ++i) updateTabLabel(i);
        }
        m_path = m_tabs->tabData(m_tabs->currentIndex()).toString();
        m_pathBar->setText(QDir::toNativeSeparators(m_path));
        {
            const QSignalBlocker blocker(m_filterBar);
            m_filterBar->setText(m_tabFilters.value(m_tabs->currentIndex()));
        }
        m_history = {m_path};
        m_historyIndex = 0;
        refresh();
    }

    QStringList locationPaths() const {
        QStringList paths;
        for (int i = 0; i < m_tabs->count(); ++i) paths.append(m_tabs->tabData(i).toString());
        return paths;
    }
    QStringList locationFilters() const {
        QStringList filters;
        for (int i = 0; i < m_tabs->count(); ++i) filters.append(m_tabFilters.value(i));
        return filters;
    }
    QStringList lockedLocationPaths() const {
        QStringList values;
        for (const auto index : m_lockedTabs) values.append(QStringLiteral("@%1").arg(index));
        return values;
    }
    int fileCount() const { return m_fileCount; }

    int selectedTab() const { return m_tabs->currentIndex(); }
    QString currentPath() const { return m_path; }
    bool canGoBack() const { return m_historyIndex > 0; }
    bool canGoForward() const { return m_historyIndex >= 0 && m_historyIndex + 1 < m_history.size(); }
    void setCallbacks(std::function<void(FilePane*)> activated, std::function<void()> historyChanged) {
        m_onActivated = std::move(activated);
        m_onHistoryChanged = std::move(historyChanged);
    }
    void setActive(bool active) {
        if (property("activePane").toBool() == active) return;
        if (!active) m_table->clearSelection();
        setProperty("activePane", active);
        style()->unpolish(this);
        style()->polish(this);
        update();
    }
    void goBack() { if (canGoBack()) navigateHistory(m_historyIndex - 1); }
    void goForward() { if (canGoForward()) navigateHistory(m_historyIndex + 1); }
    void goUp() {
        const auto parent = QFileInfo(m_path).absolutePath();
        if (parent != m_path) setPath(parent);
    }
    void refreshDirectory() { refresh(); }
    void addLocationTabAtCurrent() { addLocationTab(m_path, QString{}, true); notifyChanged(); }
    void copySelectedItems() { copySelection(false); }
    void cutSelectedItems() { copySelection(true); }
    void pasteItems() { pasteClipboard(); }
    void renameSelectedItem() { renameSelection(); }
    void deleteSelectedItems() { deleteSelection(); }
    void createNewFolder() { createFolder(); }
    bool openTerminalAt(const QString& path) const {
#if defined(Q_OS_WIN)
        // Launch Windows Terminal itself so its configured default profile is
        // used (for example, PowerShell) instead of hard-coding cmd.exe.
        const auto terminal = QStandardPaths::findExecutable(QStringLiteral("wt.exe"));
        if (!terminal.isEmpty())
            return QProcess::startDetached(terminal, {QStringLiteral("-d"), path}, path);

        // Windows Terminal may be unavailable; fall back to the installed
        // PowerShell executable rather than unexpectedly opening Command Prompt.
        auto shell = QStandardPaths::findExecutable(QStringLiteral("pwsh.exe"));
        if (shell.isEmpty()) shell = QStandardPaths::findExecutable(QStringLiteral("powershell.exe"));
        if (shell.isEmpty()) return false;
        const auto nativeShell = QDir::toNativeSeparators(shell);
        auto commandLine = QStringLiteral("\"") + nativeShell + QStringLiteral("\"");
        auto mutableCommandLine = commandLine.toStdWString();
        const auto workingDirectory = QDir::toNativeSeparators(path).toStdWString();
        STARTUPINFOW startupInfo{};
        startupInfo.cb = sizeof(startupInfo);
        PROCESS_INFORMATION processInfo{};
        const auto started = CreateProcessW(
            reinterpret_cast<LPCWSTR>(nativeShell.utf16()), mutableCommandLine.data(),
            nullptr, nullptr, FALSE, CREATE_NEW_CONSOLE, nullptr, workingDirectory.c_str(),
            &startupInfo, &processInfo);
        if (!started) return false;
        CloseHandle(processInfo.hThread);
        CloseHandle(processInfo.hProcess);
        return true;
#elif defined(Q_OS_LINUX)
        const auto terminal = QStandardPaths::findExecutable(QStringLiteral("x-terminal-emulator"));
        return !terminal.isEmpty() && QProcess::startDetached(terminal, {}, path);
#else
        Q_UNUSED(path);
        return false;
#endif
    }
    bool openExplorerAt(const QString& path) const {
        const QFileInfo info(path);
        return info.isDir() && QDesktopServices::openUrl(QUrl::fromLocalFile(info.absoluteFilePath()));
    }

protected:
    bool eventFilter(QObject* watched, QEvent* event) override {
        if (m_table && (watched == m_table || watched == m_table->viewport()) && event->type() == QEvent::ContextMenu) {
            const auto* contextEvent = static_cast<QContextMenuEvent*>(event);
            m_shiftContextMenuEvent = contextEvent->modifiers().testFlag(Qt::ShiftModifier);
        }
        Q_UNUSED(watched);
        if (event->type() == QEvent::MouseButtonPress || event->type() == QEvent::FocusIn) activate();
        return QWidget::eventFilter(watched, event);
    }

private:
    QString m_path;
    QTabBar* m_tabs = nullptr;
    QLineEdit* m_pathBar = nullptr;
    QLineEdit* m_filterBar = nullptr;
    FileTableWidget* m_table = nullptr;
    QFileIconProvider m_iconProvider;
    quint64 m_requestId = 0;
    std::function<void()> m_onChanged;
    std::function<void(FilePane*)> m_onActivated;
    std::function<void()> m_onHistoryChanged;
    QStringList m_history;
    int m_historyIndex = -1;
    int m_fileCount = 0;
    int m_sortColumn = 0;
    Qt::SortOrder m_sortOrder = Qt::AscendingOrder;
    bool m_replayingHistory = false;
    bool m_shiftContextMenuEvent = false;
    QSet<int> m_lockedTabs;
    QStringList m_tabFilters;
    bool m_loading = false;

    bool isTabLocked(int index) const {
        return index >= 0 && m_lockedTabs.contains(index);
    }

    void removeLockedTabIndex(int removed) {
        QSet<int> adjusted;
        for (const auto index : m_lockedTabs) {
            if (index < removed) adjusted.insert(index);
            else if (index > removed) adjusted.insert(index - 1);
        }
        m_lockedTabs = adjusted;
    }

    void moveLockedTabIndex(int from, int to) {
        QSet<int> adjusted;
        for (const auto index : m_lockedTabs) {
            if (index == from) adjusted.insert(to);
            else if (from < to && index > from && index <= to) adjusted.insert(index - 1);
            else if (to < from && index >= to && index < from) adjusted.insert(index + 1);
            else adjusted.insert(index);
        }
        m_lockedTabs = adjusted;
    }

    void normalizeLockedTabs() {
        QVector<bool> locked;
        locked.reserve(m_tabs->count());
        for (int i = 0; i < m_tabs->count(); ++i) locked.append(m_lockedTabs.contains(i));
        const QSignalBlocker blocker(m_tabs);
        int target = 0;
        for (int i = 0; i < locked.size(); ++i) {
            if (!locked[i]) continue;
            if (i != target) {
                m_tabs->moveTab(i, target);
                locked.move(i, target);
                if (i < m_tabFilters.size() && target < m_tabFilters.size()) m_tabFilters.move(i, target);
            }
            ++target;
        }
        m_lockedTabs.clear();
        for (int i = 0; i < locked.size(); ++i) if (locked[i]) m_lockedTabs.insert(i);
        for (int i = 0; i < m_tabs->count(); ++i) updateTabLabel(i);
    }

    void updateTabLabel(int index) {
        const auto path = m_tabs->tabData(index).toString();
        m_tabs->setTabText(index, (isTabLocked(index) ? QStringLiteral("🔒 ") : QString{}) + folderLabel(path));
    }

    static QString folderLabel(const QString& path) {
        const auto name = QFileInfo(path).fileName();
        return name.isEmpty() ? QDir::toNativeSeparators(path) : name;
    }

    void addLocationTab(const QString& path, const QString& filter = QString{}, bool allowDuplicate = false) {
        const auto clean = QDir::cleanPath(path);
        for (int i = 0; i < m_tabs->count() && !allowDuplicate; ++i) {
            if (m_tabs->tabData(i).toString() == clean) {
                m_tabs->setCurrentIndex(i);
                return;
            }
        }
        m_tabFilters.append(filter);
        const auto index = m_tabs->addTab(folderLabel(clean));
        m_tabs->setTabData(index, clean);
        m_tabs->setCurrentIndex(index);
    }

    void notifyChanged() {
        if (m_onChanged) m_onChanged();
    }

    void activate() {
        if (m_onActivated) m_onActivated(this);
    }

    void recordHistory(const QString& path) {
        if (m_replayingHistory || (m_historyIndex >= 0 && m_history.at(m_historyIndex) == path)) return;
        while (m_history.size() > m_historyIndex + 1) m_history.removeLast();
        m_history.append(path);
        m_historyIndex = m_history.size() - 1;
        if (m_onHistoryChanged) m_onHistoryChanged();
    }

    void navigateHistory(int index) {
        if (index < 0 || index >= m_history.size()) return;
        m_replayingHistory = true;
        setPath(m_history.at(index));
        m_replayingHistory = false;
        m_historyIndex = index;
        if (m_onHistoryChanged) m_onHistoryChanged();
    }

    void setPath(const QString& path) {
        const auto resolvedPath = resolvePathInput(path);
        const auto clean = QDir::cleanPath(resolvedPath);
        if (!QFileInfo(clean).isDir()) return;
        const auto current = m_tabs->currentIndex();
        if (current >= 0 && m_tabs->tabData(current).toString() == clean) return;
        m_table->clearSelection();
        if (current >= 0 && isTabLocked(current)) {
            addLocationTab(clean);
            m_path = clean;
            m_pathBar->setText(QDir::toNativeSeparators(m_path));
            recordHistory(m_path);
            refresh();
            notifyChanged();
            return;
        }
        for (int i = 0; i < m_tabs->count(); ++i) {
            if (i == current) continue;
            if (m_tabs->tabData(i).toString() == clean) {
                m_tabs->setCurrentIndex(i);
                return;
            }
        }
        if (current >= 0) {
            m_tabs->setTabData(current, clean);
            m_tabs->setTabText(current, folderLabel(clean));
            m_path = clean;
            m_pathBar->setText(QDir::toNativeSeparators(m_path));
            recordHistory(m_path);
            refresh();
        }
        notifyChanged();
    }

    void refresh() {
        m_table->clearSelection();
        const auto utf8Path = m_path.toUtf8().toStdString();
        const auto requestId = ++m_requestId;
        m_loading = true;
        auto* watcher = new QFutureWatcher<QString>(this);
        connect(watcher, &QFutureWatcher<QString>::finished, this, [this, watcher, requestId] {
            const auto json = watcher->result();
            watcher->deleteLater();
            if (requestId == m_requestId) {
                m_loading = false;
                populate(json);
            }
        });
        watcher->setFuture(QtConcurrent::run([utf8Path] {
            return rustString(read_directory(rust::Str(utf8Path.data(), utf8Path.size())));
        }));
    }

    void populate(const QString& json) {
        const auto document = QJsonDocument::fromJson(json.toUtf8());
        const auto entries = document.array();
        m_table->setSortingEnabled(false);
        m_table->setRowCount(entries.size());
        m_fileCount = 0;
        for (qsizetype row = 0; row < entries.size(); ++row) {
            const auto entry = entries.at(row).toObject();
            const auto name = entry.value("name").toString();
            const auto path = entry.value("path").toString();
            const auto isDir = entry.value("is_dir").toBool();
            if (!isDir) ++m_fileCount;
            auto* nameItem = new QTableWidgetItem(name);
            nameItem->setIcon(m_iconProvider.icon(QFileInfo(path)));
            nameItem->setData(Qt::UserRole, path);
            nameItem->setData(Qt::UserRole + 1, isDir);
            auto* extensionItem = new QTableWidgetItem(isDir ? QString{} : QFileInfo(name).suffix());
            auto* timeItem = new QTableWidgetItem(QDateTime::fromSecsSinceEpoch(entry.value("modified").toInteger()).toString("yyyy/MM/dd HH:mm"));
            timeItem->setData(Qt::UserRole + 2, entry.value("modified").toInteger());
            const auto size = entry.value("size").toInteger();
            auto* sizeItem = new QTableWidgetItem(isDir ? QString{} : QLocale().formattedDataSize(size));
            sizeItem->setData(Qt::UserRole + 2, size);
            sizeItem->setTextAlignment(Qt::AlignRight | Qt::AlignVCenter);
            m_table->setItem(static_cast<int>(row), 0, nameItem);
            m_table->setItem(static_cast<int>(row), 1, extensionItem);
            m_table->setItem(static_cast<int>(row), 2, timeItem);
            m_table->setItem(static_cast<int>(row), 3, sizeItem);
        }
        sortRows(false);
        applyFilter();
        if (m_onChanged) m_onChanged();
    }

    void sortRows(bool preserveSelection = true) {
        using Row = QVector<QTableWidgetItem*>;
        const auto selected = preserveSelection ? selectedPaths() : QStringList{};
        QCollator collator;
        collator.setNumericMode(true);
        collator.setCaseSensitivity(Qt::CaseInsensitive);
        QVector<Row> rows;
        rows.reserve(m_table->rowCount());
        for (int row = 0; row < m_table->rowCount(); ++row) {
            Row items;
            for (int column = 0; column < m_table->columnCount(); ++column) items.append(m_table->takeItem(row, column));
            rows.append(std::move(items));
        }
        std::stable_sort(rows.begin(), rows.end(), [this, collator](const Row& left, const Row& right) {
            const bool leftDir = left[0]->data(Qt::UserRole + 1).toBool();
            const bool rightDir = right[0]->data(Qt::UserRole + 1).toBool();
            if (leftDir != rightDir) return leftDir;
            const auto* a = left[m_sortColumn];
            const auto* b = right[m_sortColumn];
            int comparison = 0;
            if (m_sortColumn == 2 || m_sortColumn == 3) {
                const auto av = a->data(Qt::UserRole + 2).toLongLong();
                const auto bv = b->data(Qt::UserRole + 2).toLongLong();
                comparison = av < bv ? -1 : av > bv ? 1 : 0;
            } else {
                comparison = collator.compare(a->text(), b->text());
            }
            return m_sortOrder == Qt::AscendingOrder ? comparison < 0 : comparison > 0;
        });
        m_table->setRowCount(0);
        m_table->setRowCount(rows.size());
        for (int row = 0; row < rows.size(); ++row)
            for (int column = 0; column < rows[row].size(); ++column)
                m_table->setItem(row, column, rows[row][column]);
        m_table->horizontalHeader()->setSortIndicator(m_sortColumn, m_sortOrder);
        for (const auto& path : selected) {
            for (int row = 0; row < m_table->rowCount(); ++row)
                if (m_table->item(row, 0)->data(Qt::UserRole).toString() == path) m_table->selectRow(row);
        }
    }

    void applyFilter() {
        const QRegularExpression expression(m_filterBar->text(), QRegularExpression::CaseInsensitiveOption);
        const auto valid = m_filterBar->text().isEmpty() || expression.isValid();
        m_filterBar->setStyleSheet(valid ? QString{} : QStringLiteral("QLineEdit { border: 1px solid #e45b64; }"));
        m_table->clearSelection();
        for (int row = 0; row < m_table->rowCount(); ++row) {
            const auto name = m_table->item(row, 0)->text();
            m_table->setRowHidden(row, valid && !m_filterBar->text().isEmpty() && !expression.match(name).hasMatch());
        }
    }

    void selectBoundaryRow(bool last) {
        const auto count = m_table->rowCount();
        for (int step = 0; step < count; ++step) {
            const auto row = last ? count - 1 - step : step;
            if (m_table->isRowHidden(row)) continue;
            m_table->setCurrentCell(row, 0);
            m_table->selectRow(row);
            return;
        }
    }

    void addShortcut(const QKeySequence& sequence, std::function<void()> action) {
        auto* shortcut = new QShortcut(sequence, m_table);
        shortcut->setContext(Qt::WidgetWithChildrenShortcut);
        connect(shortcut, &QShortcut::activated, this, [action = std::move(action)] { action(); });
        // Qt ignores a key that matches two shortcuts; make that visible instead of failing silently.
        connect(shortcut, &QShortcut::activatedAmbiguously, this, [this, sequence] {
            showStatusMessage(tr("Shortcut %1 is ambiguous and was ignored").arg(sequence.toString(QKeySequence::NativeText)));
        });
    }

    void showStatusMessage(const QString& message, int milliseconds = 10000) const {
        if (auto* mainWindow = qobject_cast<QMainWindow*>(window()))
            mainWindow->statusBar()->showMessage(message, milliseconds);
    }

    // Explains why selectedPaths() is empty (used for status-bar diagnostics).
    QString selectionDiagnostic(const QModelIndex& hit = QModelIndex{}) const {
        const auto* focus = QApplication::focusWidget();
        const auto state = tr(" [selected=%1, loading=%2, focus=%3, tab=%4]")
                               .arg(m_table->selectionModel()->selectedRows().size())
                               .arg(m_loading ? 1 : 0)
                               .arg(focus ? QString::fromLatin1(focus->metaObject()->className()) : QStringLiteral("none"))
                               .arg(m_tabs->currentIndex());
        return selectionReason(hit) + state;
    }

    QString selectionReason(const QModelIndex& hit) const {
        if (m_loading) return tr("folder list is still loading");
        auto index = hit;
        if (!index.isValid()) {
            const auto selected = m_table->selectionModel()->selectedRows();
            if (selected.isEmpty()) return tr("no item is selected");
            index = selected.first();
        }
        const auto* item = m_table->item(index.row(), 0);
        const auto path = item ? item->data(Qt::UserRole).toString() : QString{};
        if (path.isEmpty()) return tr("row has no path");
        if (!QFileInfo(path).exists()) return tr("item no longer exists: %1").arg(QDir::toNativeSeparators(path));
        return tr("item is not in the current folder: %1 (current: %2)")
            .arg(QDir::toNativeSeparators(path), QDir::toNativeSeparators(m_path));
    }

    QStringList selectedPaths() const {
        QStringList paths;
        QSet<int> rows;
        for (const auto& index : m_table->selectionModel()->selectedRows()) rows.insert(index.row());
        for (const auto row : rows) {
            const auto* item = m_table->item(row, 0);
            if (!item) continue;
            const auto path = item->data(Qt::UserRole).toString();
            const QFileInfo info(path);
            if (path.isEmpty() || !info.exists() || QDir::cleanPath(info.absolutePath()) != QDir::cleanPath(m_path)) continue;
            paths.append(path);
        }
        return paths;
    }

    static void refreshOpenPanes(const QStringList& directories) {
        for (auto* widget : QApplication::allWidgets()) {
            auto* pane = dynamic_cast<FilePane*>(widget);
            if (pane && directories.contains(QDir::cleanPath(pane->m_path))) pane->refresh();
        }
    }

    void showContextMenu(const QPoint& position, bool requestShellMenu = false) {
        activate();
        const auto index = m_table->indexAt(position);
        if (index.isValid()) {
            bool rowSelected = false;
            for (const auto& selected : m_table->selectionModel()->selectedRows())
                if (selected.row() == index.row()) { rowSelected = true; break; }
            if (!rowSelected) {
                m_table->clearSelection();
                m_table->setCurrentCell(index.row(), index.column());
                m_table->selectRow(index.row());
            }
        } else {
            m_table->clearSelection();
        }
        const auto paths = selectedPaths();
#if defined(Q_OS_WIN)
        if (requestShellMenu && paths.isEmpty()) {
            const auto reason = index.isValid() ? selectionDiagnostic(index) : tr("no file/folder under the cursor");
            showStatusMessage(tr("Shell menu not shown: %1").arg(reason));
        }
        if (requestShellMenu && !paths.isEmpty()) {
            QString shellMenuError;
            if (showNativeShellContextMenu(paths, reinterpret_cast<HWND>(window()->winId()),
                                           m_table->viewport()->mapToGlobal(position), &shellMenuError)) return;
            if (auto* mainWindow = qobject_cast<QMainWindow*>(window()))
                mainWindow->statusBar()->showMessage(tr("Shell menu unavailable: %1").arg(shellMenuError), 8000);
        }
#endif
        QMenu menu(m_table);
        auto* open = menu.addAction(tr("開く"));
        open->setEnabled(paths.size() == 1);
        auto* openInNewTab = menu.addAction(tr("新しいタブで開く"));
        openInNewTab->setEnabled(paths.size() == 1 && QFileInfo(paths.first()).isDir());
        auto* copyPath = menu.addAction(tr("パスのコピー"));
        copyPath->setEnabled(paths.size() == 1);
        auto* terminal = menu.addAction(terminalActionText());
        QString terminalDirectory = m_path;
        if (paths.size() == 1 && QFileInfo(paths.first()).isDir()) terminalDirectory = paths.first();
        terminal->setEnabled(paths.size() <= 1 && QFileInfo(terminalDirectory).isDir());
        auto explorerDirectory = terminalDirectory;
        if (paths.size() == 1 && !QFileInfo(paths.first()).isDir())
            explorerDirectory = QFileInfo(paths.first()).absolutePath();
        auto* explorer = menu.addAction(tr("Explorerを開く"));
        explorer->setEnabled(paths.size() <= 1 && QFileInfo(explorerDirectory).isDir());
        auto* copy = menu.addAction(tr("コピー"));
        copy->setEnabled(!paths.isEmpty());
        auto* cut = menu.addAction(tr("切り取り"));
        cut->setEnabled(!paths.isEmpty());
        auto* paste = menu.addAction(tr("貼り付け"));
        paste->setEnabled(!QApplication::clipboard()->mimeData()->urls().isEmpty());
        menu.addSeparator();
        auto* newFolder = menu.addAction(tr("新しいフォルダー"));
        auto* rename = menu.addAction(tr("名前を変更"));
        rename->setEnabled(paths.size() == 1);
        auto* remove = menu.addAction(tr("削除"));
        remove->setEnabled(!paths.isEmpty());

        auto* chosen = menu.exec(m_table->viewport()->mapToGlobal(position));
        if (chosen == open) openSelection();
        else if (chosen == openInNewTab && paths.size() == 1) { addLocationTab(paths.first()); notifyChanged(); }
        else if (chosen == copyPath && paths.size() == 1) copySelectedPaths();
        else if (chosen == terminal && !openTerminalAt(terminalDirectory)) {
            QMessageBox::warning(this, tr("端末を開けません"), tr("この環境でターミナルを起動できませんでした。"));
        }
        else if (chosen == explorer && !openExplorerAt(explorerDirectory)) {
            QMessageBox::warning(this, tr("Explorerを開けません"), tr("このフォルダーを開けませんでした。"));
        }
        else if (chosen == copy) copySelection(false);
        else if (chosen == cut) copySelection(true);
        else if (chosen == paste) pasteClipboard();
        else if (chosen == newFolder) createFolder();
        else if (chosen == rename) renameSelection();
        else if (chosen == remove) deleteSelection();
    }

    void openSelection() {
        const auto paths = selectedPaths();
        if (paths.size() != 1) return;
        openPath(paths.first());
    }

    // Shared by Enter, the context menu and double-click so every route
    // behaves the same (e.g. .bat/.cmd run in their own folder).
    void openPath(const QString& path) {
        if (QFileInfo(path).isDir()) setPath(path);
#if defined(Q_OS_WIN)
        else if (QFileInfo(path).suffix().compare(QStringLiteral("bat"), Qt::CaseInsensitive) == 0 ||
                 QFileInfo(path).suffix().compare(QStringLiteral("cmd"), Qt::CaseInsensitive) == 0) {
            // Delegate batch-file execution to the Windows shell so it uses
            // the same file association and command parsing as Explorer.
            const QFileInfo script(path);
            const auto nativePath = QDir::toNativeSeparators(script.absoluteFilePath());
            const auto workingDirectory = QDir::toNativeSeparators(script.absolutePath());
            const auto result = reinterpret_cast<INT_PTR>(ShellExecuteW(
                nullptr, L"open", reinterpret_cast<LPCWSTR>(nativePath.utf16()), nullptr,
                reinterpret_cast<LPCWSTR>(workingDirectory.utf16()), SW_SHOWNORMAL));
            if (result <= 32)
                QMessageBox::warning(this, tr("バッチファイルを実行できません"),
                                     tr("Windows がこのバッチファイルを実行できませんでした（エラー %1）。").arg(result));
        }
#endif
        else if (QFileInfo(path).suffix().compare(QStringLiteral("lnk"), Qt::CaseInsensitive) == 0) {
            const auto target = shortcutTargetPath(path);
            if (QFileInfo(target).isDir()) setPath(target);
            else QDesktopServices::openUrl(QUrl::fromLocalFile(path));
        } else QDesktopServices::openUrl(QUrl::fromLocalFile(path));
    }

    void copySelection(bool cut) {
        const auto paths = selectedPaths();
        if (paths.isEmpty()) return;
        auto* mimeData = new QMimeData;
        QList<QUrl> urls;
        for (const auto& path : paths) urls.append(QUrl::fromLocalFile(path));
        mimeData->setUrls(urls);
        mimeData->setData("application/x-lightweight-file-manager-operation", cut ? "move" : "copy");
#if defined(Q_OS_WIN)
        if (cut) {
            QByteArray effect(sizeof(quint32), Qt::Uninitialized);
            qToLittleEndian<quint32>(2, reinterpret_cast<uchar*>(effect.data()));
            mimeData->setData(QStringLiteral("Preferred DropEffect"), effect);
        }
#endif
        QApplication::clipboard()->setMimeData(mimeData);
    }

    void copySelectedPaths() {
        const auto paths = selectedPaths();
        if (paths.isEmpty()) return;
        QStringList nativePaths;
        nativePaths.reserve(paths.size());
        for (const auto& path : paths) nativePaths.append(QDir::toNativeSeparators(QFileInfo(path).absoluteFilePath()));
        QApplication::clipboard()->setText(nativePaths.join(QStringLiteral("\r\n")));
    }

    void pasteClipboard() {
        const auto* mimeData = QApplication::clipboard()->mimeData();
        const auto urls = mimeData->urls();
        if (urls.isEmpty()) return;
        auto moving = mimeData->data("application/x-lightweight-file-manager-operation") == "move";
#if defined(Q_OS_WIN)
        if (!moving && mimeData->hasFormat(QStringLiteral("Preferred DropEffect"))) {
            const auto effect = mimeData->data(QStringLiteral("Preferred DropEffect"));
            if (effect.size() >= static_cast<qsizetype>(sizeof(quint32)))
                moving = qFromLittleEndian<quint32>(reinterpret_cast<const uchar*>(effect.constData())) == 2;
        }
#endif
        pasteUrls(urls, m_path, moving);
    }

    void dropUrls(const QList<QUrl>& urls, const QPoint& position) {
        auto destination = m_path;
        const auto index = m_table->indexAt(position);
        if (index.isValid()) {
            const auto* item = m_table->item(index.row(), 0);
            if (item && item->data(Qt::UserRole + 1).toBool()) destination = item->data(Qt::UserRole).toString();
        }
        pasteUrls(urls, destination, false);
    }

    void pasteUrls(const QList<QUrl>& urls, const QString& destinationDirectory, bool moving) {
        QStringList errors;
        QStringList affectedDirectories{destinationDirectory};
        bool cancelled = false;
        bool movedAny = false;
        bool skipped = false;
        for (const auto& url : urls) {
            if (!url.isLocalFile()) continue;
            const auto source = url.toLocalFile();
            const auto destination = QDir(destinationDirectory).filePath(QFileInfo(source).fileName());
            if (QDir::cleanPath(source) == QDir::cleanPath(destination)) { skipped = true; continue; }
            const QFileInfo destinationInfo(destination);
            auto replace = false;
            if (destinationInfo.exists()) {
                QMessageBox choice(this);
                choice.setWindowTitle(tr("同名ファイルがあります"));
                choice.setText(tr("%1 は既に存在します。").arg(QFileInfo(destination).fileName()));
                auto* overwrite = choice.addButton(tr("上書き"), QMessageBox::AcceptRole);
                auto* keepBoth = choice.addButton(tr("別名でコピー"), QMessageBox::ActionRole);
                auto* skip = choice.addButton(tr("スキップ"), QMessageBox::DestructiveRole);
                auto* cancel = choice.addButton(tr("キャンセル"), QMessageBox::RejectRole);
                choice.setDefaultButton(qobject_cast<QPushButton*>(keepBoth));
                choice.setEscapeButton(cancel);
                choice.exec();
                if (choice.clickedButton() == cancel) { cancelled = true; break; }
                if (choice.clickedButton() == skip || choice.clickedButton() == nullptr) { skipped = true; continue; }
                replace = choice.clickedButton() == overwrite;
                if (choice.clickedButton() == keepBoth) {
                    const auto sourceName = QFileInfo(source).fileName();
                    const auto sourceInfo = QFileInfo(sourceName);
                    const auto base = sourceInfo.completeBaseName();
                    const auto suffix = sourceInfo.completeSuffix();
                    const auto suggestion = suffix.isEmpty() ? base + tr(" - コピー")
                                                             : base + tr(" - コピー.") + suffix;
                    bool accepted = false;
                    const auto newName = QInputDialog::getText(this, tr("複製の名前"), tr("新しいファイル名"),
                                                               QLineEdit::Normal, suggestion, &accepted).trimmed();
                    if (!accepted || newName.isEmpty()) { skipped = true; continue; }
                    const auto renamedDestination = QDir(destinationDirectory).filePath(newName);
                    if (QFileInfo::exists(renamedDestination)) {
                        errors.append(newName + tr(": その名前は既に使われています"));
                        continue;
                    }
                    const auto copyError = coreCopyPath(source, renamedDestination);
                    affectedDirectories.append(QFileInfo(source).absolutePath());
                    if (!copyError.isEmpty()) errors.append(newName + QStringLiteral(": ") + copyError);
                    continue;
                }
            }
            QString error;
            const auto cleanSource = QDir::cleanPath(source);
            const auto cleanDestination = QDir::cleanPath(destination);
            if (replace && (cleanDestination.startsWith(cleanSource + QLatin1Char('/'), Qt::CaseInsensitive)
                            || cleanSource.startsWith(cleanDestination + QLatin1Char('/'), Qt::CaseInsensitive))) {
                error = tr("cannot replace: the source and destination contain each other");
            } else if (moving && replace) {
                // Replace the destination safely first, then remove the original.
                error = coreCopyPathReplace(source, destination);
                if (error.isEmpty()) {
                    const auto removeError = coreRemovePath(source);
                    if (!removeError.isEmpty()) error = tr("copied, but the original could not be removed: %1").arg(removeError);
                }
            } else {
                error = moving ? coreMovePath(source, destination)
                               : replace ? coreCopyPathReplace(source, destination) : coreCopyPath(source, destination);
            }
            affectedDirectories.append(QFileInfo(source).absolutePath());
            if (!error.isEmpty()) errors.append(QFileInfo(source).fileName() + QStringLiteral(": ") + error);
            else movedAny = movedAny || moving;
        }
        refreshOpenPanes(affectedDirectories);
        if (!errors.isEmpty()) QMessageBox::warning(this, tr("貼り付けできません"), errors.join('\n'));
        else if (moving && movedAny && !cancelled && !skipped) QApplication::clipboard()->clear();
    }

    void createFolder() {
        bool accepted = false;
        const auto name = QInputDialog::getText(this, tr("新しいフォルダー"), tr("フォルダー名"),
                                                QLineEdit::Normal, QString{}, &accepted).trimmed();
        if (!accepted || name.isEmpty()) return;
        const auto path = QDir(m_path).filePath(name);
        const auto error = coreCreateDirectory(path);
        if (!error.isEmpty()) QMessageBox::warning(this, tr("作成できません"), error);
        else refreshOpenPanes({m_path});
    }

    void renameSelection() {
        const auto paths = selectedPaths();
        if (paths.size() != 1) return;
        const auto source = paths.first();
        bool accepted = false;
        const auto name = QInputDialog::getText(this, tr("名前を変更"), tr("名前"),
                                                QLineEdit::Normal, QFileInfo(source).fileName(), &accepted).trimmed();
        if (!accepted || name.isEmpty() || name == QFileInfo(source).fileName()) return;
        const auto destination = QDir(QFileInfo(source).absolutePath()).filePath(name);
        const auto error = coreRenamePath(source, destination);
        if (!error.isEmpty()) QMessageBox::warning(this, tr("名前を変更できません"), error);
        else refreshOpenPanes({QFileInfo(source).absolutePath()});
    }

    void deleteSelection() {
        const auto paths = selectedPaths();
        if (paths.isEmpty()) {
            showStatusMessage(tr("Delete: nothing to delete: %1").arg(selectionDiagnostic()));
            return;
        }
        QMessageBox confirmation(this);
        confirmation.setWindowTitle(tr("削除の確認"));
        confirmation.setText(tr("選択した %1 件を完全に削除しますか？").arg(paths.size()));
        confirmation.setIcon(QMessageBox::Warning);
        auto* deleteButton = confirmation.addButton(tr("削除"), QMessageBox::DestructiveRole);
        auto* cancelButton = confirmation.addButton(tr("キャンセル"), QMessageBox::RejectRole);
        confirmation.setDefaultButton(qobject_cast<QPushButton*>(cancelButton));
        confirmation.setEscapeButton(cancelButton);
        confirmation.setStyleSheet("QPushButton:default { border: 2px solid #79aaff; background: #304966; color: white; font-weight: 600; } QPushButton { min-width: 90px; min-height: 28px; }");
        deleteButton->setStyleSheet("QPushButton { background: #653840; color: white; }");
        cancelButton->setFocus(Qt::OtherFocusReason);
        confirmation.exec();
        const auto answer = confirmation.clickedButton() == deleteButton ? QMessageBox::Yes : QMessageBox::No;
        if (answer != QMessageBox::Yes) return;
        QStringList errors;
        for (const auto& path : paths) {
            const auto error = coreRemovePath(path);
            if (!error.isEmpty()) errors.append(QFileInfo(path).fileName() + QStringLiteral(": ") + error);
        }
        QStringList affectedDirectories;
        for (const auto& path : paths) affectedDirectories.append(QFileInfo(path).absolutePath());
        refreshOpenPanes(affectedDirectories);
        refresh();
        if (!errors.isEmpty()) QMessageBox::warning(this, tr("削除できません"), errors.join('\n'));
    }
};

class MainWindow final : public QMainWindow {
    struct PaneState {
        QStringList paths;
        QStringList lockedPaths;
        QStringList filters;
        int currentTab = 0;
    };

    struct Workspace {
        QString name;
        QString icon;
        int visiblePaneCount = 1;
        QWidget* page = nullptr;
        QSplitter* splitter = nullptr;
        QToolButton* button = nullptr;
        QVector<FilePane*> panes;
        QList<int> savedSplitSizes;
    };

public:
    MainWindow() {
        setWindowTitle(tr("Lightweight File Manager"));
        setWindowIcon(applicationIcon());
        resize(1360, 860);
        menuBar()->setStyleSheet("QMenuBar { color: #cbd2dd; background: #171c24; } QMenuBar::item { padding: 6px 10px; background: transparent; } QMenuBar::item:selected { background: #2a3442; }");

        auto* root = new QWidget(this);
        root->setObjectName("appRoot");
        root->setStyleSheet(R"(
            QWidget#appRoot { background: #11151b; color: #cbd2dd; }
            QWidget#filePane[activePane="true"] { border: 2px solid #71a7ff; }
            QMenuBar { color: #cbd2dd; background: #171c24; }
            QMenuBar::item { padding: 6px 10px; background: transparent; }
            QMenuBar::item:selected { background: #2a3442; }
            QToolBar { background: #1b212a; border: 0; spacing: 4px; padding: 4px 8px; }
            QToolBar QToolButton { padding: 3px 6px; }
            QToolButton, QPushButton { color: #cbd2dd; background: #252d38; border: 1px solid #303946; border-radius: 5px; padding: 6px 10px; }
            QToolButton:hover, QPushButton:hover { background: #303b49; }
            QPushButton#splitButton { font-size: 12pt; font-weight: 600; padding: 3px 8px; }
            QLineEdit { color: #d9e0e9; background: #11161d; border: 1px solid #303946; border-radius: 5px; padding: 7px 9px; selection-background-color: #46658e; }
            QTabBar { background: #171c24; }
            QTabBar::tab { color: #aeb8c6; background: #171c24; border: 0; padding: 4px 8px; min-height: 18px; }
            QTabBar::tab:selected { color: #e6eaf0; background: #2a3442; border-radius: 5px; }
            QTableWidget { color: #d9e0e9; background: #141920; alternate-background-color: #171e27; border: 0; selection-background-color: #365273; selection-color: #ffffff; outline: 0; }
            QTableWidget::item:selected { background: #365273; color: #ffffff; }
            QHeaderView::section { color: #aeb8c6; background: #1d242e; border: 0; border-bottom: 1px solid #303946; padding: 4px 10px; }
            QTableWidget::item { padding: 5px 8px; }
            QSplitter::handle { background: #303946; }
            QStatusBar { color: #9ca7b8; background: #1b212a; border-top: 1px solid #303946; }
            QMenu { color: #cbd2dd; background: #1b212a; border: 1px solid #303946; }
            QMenu::item:selected { background: #2a3442; }
        )");
        auto* row = new QHBoxLayout(root);
        row->setContentsMargins(0, 0, 0, 0);
        row->setSpacing(0);

        auto* content = new QWidget(root);
        auto* contentLayout = new QVBoxLayout(content);
        contentLayout->setContentsMargins(12, 8, 12, 8);
        contentLayout->setSpacing(8);

        auto* fileMenu = menuBar()->addMenu(tr("ファイル"));
        auto* editMenu = menuBar()->addMenu(tr("編集"));
        auto* viewMenu = menuBar()->addMenu(tr("表示"));
        auto* helpMenu = menuBar()->addMenu(tr("ヘルプ"));

        auto* newTabAction = fileMenu->addAction(tr("新しい場所タブ"));
        auto* exportLayoutAction = fileMenu->addAction(tr("タブ・分割構成をエクスポート..."));
        auto* importLayoutAction = fileMenu->addAction(tr("タブ・分割構成をインポート..."));
        auto* terminalAction = fileMenu->addAction(terminalActionText());
        terminalAction->setToolTip(tr("現在のフォルダーを作業場所として開きます"));
        auto* explorerAction = fileMenu->addAction(explorerIcon(), tr("Explorerを開く"));
        explorerAction->setToolTip(tr("現在のフォルダーをExplorerで開きます"));
        fileMenu->addSeparator();
        auto* exitAction = fileMenu->addAction(tr("終了"));
        connect(newTabAction, &QAction::triggered, this, [this] {
            if (auto* pane = currentPane()) pane->addLocationTabAtCurrent();
        });
        connect(exportLayoutAction, &QAction::triggered, this, [this] { exportWorkspaceConfig(); });
        connect(importLayoutAction, &QAction::triggered, this, [this] { importWorkspaceConfig(); });
        connect(terminalAction, &QAction::triggered, this, [this] {
            auto* pane = currentPane();
            if (pane && !pane->openTerminalAt(pane->currentPath()))
                QMessageBox::warning(this, tr("端末を開けません"), tr("この環境でターミナルを起動できませんでした。"));
        });
        connect(explorerAction, &QAction::triggered, this, [this] {
            auto* pane = currentPane();
            if (pane && !pane->openExplorerAt(pane->currentPath()))
                QMessageBox::warning(this, tr("Explorerを開けません"), tr("このフォルダーを開けませんでした。"));
        });
        connect(exitAction, &QAction::triggered, this, &QWidget::close);

        auto* newFolderAction = editMenu->addAction(tr("新しいフォルダー  (Ctrl+Shift+N)"));
        auto* copyAction = editMenu->addAction(tr("コピー  (Ctrl+C)"));
        auto* cutAction = editMenu->addAction(tr("切り取り  (Ctrl+X)"));
        auto* pasteAction = editMenu->addAction(tr("貼り付け  (Ctrl+V)"));
        auto* renameAction = editMenu->addAction(tr("名前を変更  (F2)"));
        auto* deleteAction = editMenu->addAction(tr("削除  (Delete)"));
        connect(newFolderAction, &QAction::triggered, this, [this] { if (auto* pane = currentPane()) pane->createNewFolder(); });
        connect(copyAction, &QAction::triggered, this, [this] { if (auto* pane = currentPane()) pane->copySelectedItems(); });
        connect(cutAction, &QAction::triggered, this, [this] { if (auto* pane = currentPane()) pane->cutSelectedItems(); });
        connect(pasteAction, &QAction::triggered, this, [this] { if (auto* pane = currentPane()) pane->pasteItems(); });
        connect(renameAction, &QAction::triggered, this, [this] { if (auto* pane = currentPane()) pane->renameSelectedItem(); });
        connect(deleteAction, &QAction::triggered, this, [this] { if (auto* pane = currentPane()) pane->deleteSelectedItems(); });

        auto* refreshAction = viewMenu->addAction(toolbarIcon(QStringLiteral("refresh")), tr("更新 (F5)"));
        refreshAction->setShortcut(QKeySequence(Qt::Key_F5));
        connect(refreshAction, &QAction::triggered, this, [this] { if (auto* pane = currentPane()) pane->refreshDirectory(); });
        auto* viewSplitMenu = viewMenu->addMenu(tr("分割"));
        auto* viewHorizontalSplit = viewSplitMenu->addAction(tr("左右に分割"));
        auto* viewVerticalSplit = viewSplitMenu->addAction(tr("上下に分割"));
        auto* viewClearSplit = viewSplitMenu->addAction(tr("分割解除"));
        connect(viewHorizontalSplit, &QAction::triggered, this, [this] { setSplitOrientation(Qt::Horizontal); });
        connect(viewVerticalSplit, &QAction::triggered, this, [this] { setSplitOrientation(Qt::Vertical); });
        connect(viewClearSplit, &QAction::triggered, this, [this] { clearSplit(); });

        auto* aboutAction = helpMenu->addAction(tr("バージョン情報"));
        connect(aboutAction, &QAction::triggered, this, [this] {
            QMessageBox::about(this, tr("Lightweight File Managerについて"),
                               tr("Lightweight File Manager\nVersion 0.8.8\n\nRust + Qt 6 Widgets"));
        });

        auto* toolbar = new QToolBar(tr("ナビゲーション"), content);
        toolbar->setMovable(false);
        toolbar->setIconSize(QSize(22, 22));
        m_backAction = toolbar->addAction(toolbarIcon(QStringLiteral("back")), tr("戻る"));
        m_forwardAction = toolbar->addAction(toolbarIcon(QStringLiteral("forward")), tr("進む"));
        auto* upAction = toolbar->addAction(toolbarIcon(QStringLiteral("up")), tr("上へ"));
        toolbar->addAction(refreshAction);
        connect(m_backAction, &QAction::triggered, this, [this] { if (auto* pane = currentPane()) pane->goBack(); });
        connect(m_forwardAction, &QAction::triggered, this, [this] { if (auto* pane = currentPane()) pane->goForward(); });
        connect(upAction, &QAction::triggered, this, [this] { if (auto* pane = currentPane()) pane->goUp(); });
        auto* terminalToolbarAction = toolbar->addAction(terminalIcon(), terminalActionText());
        terminalToolbarAction->setToolTip(terminalActionText());
        connect(terminalToolbarAction, &QAction::triggered, this, [this] {
            auto* pane = currentPane();
            if (pane && !pane->openTerminalAt(pane->currentPath()))
                QMessageBox::warning(this, tr("端末を開けません"), tr("この環境でターミナルを起動できませんでした。"));
        });
        auto* explorerToolbarAction = toolbar->addAction(explorerIcon(), tr("Explorerを開く"));
        explorerToolbarAction->setToolTip(tr("現在のフォルダーをExplorerで開きます"));
        connect(explorerToolbarAction, &QAction::triggered, this, [this] {
            auto* pane = currentPane();
            if (pane && !pane->openExplorerAt(pane->currentPath()))
                QMessageBox::warning(this, tr("Explorerを開けません"), tr("このフォルダーを開けませんでした。"));
        });
        m_splitButton = new QPushButton(tr("分割 1"), toolbar);
        m_splitButton->setObjectName("splitButton");
        m_splitButton->setIcon(splitIndicatorIcon(1));
        m_splitButton->setIconSize(QSize(22, 20));
        m_splitButton->setMinimumHeight(34);
        auto* splitMenu = new QMenu(m_splitButton);
        auto* horizontalSplit = splitMenu->addAction(tr("左右に分割"));
        auto* verticalSplit = splitMenu->addAction(tr("上下に分割"));
        splitMenu->addSeparator();
        auto* removeSplit = splitMenu->addAction(tr("分割解除"));
        m_splitButton->setMenu(splitMenu);
        toolbar->addWidget(m_splitButton);
        contentLayout->addWidget(toolbar);

        const auto home = QDir::homePath();
        auto* workspaceArea = new QWidget(content);
        auto* workspaceLayout = new QHBoxLayout(workspaceArea);
        workspaceLayout->setContentsMargins(0, 0, 0, 0);
        workspaceLayout->setSpacing(8);
        auto* workspaceNav = new QWidget(workspaceArea);
        workspaceNav->setFixedWidth(220);
        workspaceNav->setStyleSheet("background: #171c24;");
        auto* workspaceNavLayout = new QVBoxLayout(workspaceNav);
        workspaceNavLayout->setContentsMargins(0, 0, 0, 0);
        workspaceNavLayout->setSpacing(8);
        auto* workspaceTabScroll = new QScrollArea(workspaceNav);
        workspaceTabScroll->setFrameShape(QFrame::NoFrame);
        workspaceTabScroll->setStyleSheet("QScrollArea { background: #171c24; border: 0; }");
        workspaceTabScroll->viewport()->setStyleSheet("background: #171c24;");
        workspaceTabScroll->setWidgetResizable(true);
        workspaceTabScroll->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
        workspaceTabScroll->setVerticalScrollBarPolicy(Qt::ScrollBarAsNeeded);
        workspaceTabScroll->setFixedWidth(190);
        m_workspaceTabsWidget = new QWidget;
        m_workspaceTabsWidget->setObjectName("workspaceTabs");
        m_workspaceTabsWidget->setSizePolicy(QSizePolicy::Preferred, QSizePolicy::Expanding);
        m_workspaceTabsLayout = new QVBoxLayout(m_workspaceTabsWidget);
        m_workspaceTabsLayout->setContentsMargins(4, 4, 4, 4);
        m_workspaceTabsLayout->setSpacing(3);
        m_workspaceTabsLayout->addStretch(1);
        workspaceTabScroll->setWidget(m_workspaceTabsWidget);
        m_pages = new QStackedWidget(workspaceArea);
        workspaceNavLayout->addWidget(workspaceTabScroll, 1);
        auto* addButton = new QToolButton(workspaceNav);
        addButton->setText("＋");
        addButton->setToolTip(tr("メインタブを追加"));
        addButton->setFixedHeight(38);
        addButton->setStyleSheet("QToolButton { color: #d8e5f8; background: #252d38; border: 1px solid #303946; border-radius: 6px; font-size: 14pt; }");
        workspaceNavLayout->addWidget(addButton);
        workspaceLayout->addWidget(workspaceNav);
        workspaceLayout->addWidget(m_pages, 1);
        connect(addButton, &QToolButton::clicked, this, [this, home] {
            PaneState pane;
            pane.paths = {home};
            addWorkspace(tr("新規"), QStringLiteral("＋"), Qt::Horizontal, {pane}, {}, true);
        });
        contentLayout->addWidget(workspaceArea, 1);
        connect(horizontalSplit, &QAction::triggered, this, [this] {
            setSplitOrientation(Qt::Horizontal);
        });
        connect(verticalSplit, &QAction::triggered, this, [this] {
            setSplitOrientation(Qt::Vertical);
        });
        connect(removeSplit, &QAction::triggered, this, [this] { clearSplit(); });
        row->addWidget(content, 1);
        setCentralWidget(root);

        loadSettings(home);
        updateStatus();
    }

protected:
    bool eventFilter(QObject* watched, QEvent* event) override {
        auto* button = qobject_cast<QToolButton*>(watched);
        if (button && button->property("workspaceTab").toBool()) {
            if (event->type() == QEvent::MouseButtonPress) {
                button->setProperty("dragStart", static_cast<QPoint>(static_cast<QMouseEvent*>(event)->position().toPoint()));
            } else if (event->type() == QEvent::MouseMove) {
                auto* mouse = static_cast<QMouseEvent*>(event);
                if ((mouse->buttons() & Qt::LeftButton) &&
                    (mouse->position().toPoint() - button->property("dragStart").toPoint()).manhattanLength() >= QApplication::startDragDistance()) {
                    auto* mime = new QMimeData;
                    mime->setText(QString::number(reinterpret_cast<quintptr>(button), 16));
                    QDrag drag(button);
                    drag.setMimeData(mime);
                    drag.exec(Qt::MoveAction);
                    return true;
                }
            } else if (event->type() == QEvent::DragEnter) {
                auto* drag = static_cast<QDragEnterEvent*>(event);
                if (!drag->mimeData()->text().isEmpty()) drag->acceptProposedAction();
                return true;
            } else if (event->type() == QEvent::Drop) {
                auto* drop = static_cast<QDropEvent*>(event);
                bool ok = false;
                const auto raw = drop->mimeData()->text().toULongLong(&ok, 16);
                auto* source = ok ? reinterpret_cast<QToolButton*>(static_cast<quintptr>(raw)) : nullptr;
                int from = -1, to = -1;
                for (int i = 0; i < m_workspaces.size(); ++i) {
                    if (m_workspaces[i].button == source) from = i;
                    if (m_workspaces[i].button == button) to = i;
                }
                if (from >= 0 && to >= 0 && from != to) {
                    const auto pos = drop->position().toPoint();
                    if (pos.y() > button->height() / 2) ++to;
                    reorderWorkspace(from, to);
                }
                drop->acceptProposedAction();
                return true;
            }
        }
        return QMainWindow::eventFilter(watched, event);
    }

    void closeEvent(QCloseEvent* event) override {
        saveSettings();
        QMainWindow::closeEvent(event);
    }

private:
    QStackedWidget* m_pages = nullptr;
    QWidget* m_workspaceTabsWidget = nullptr;
    QVBoxLayout* m_workspaceTabsLayout = nullptr;
    QAction* m_backAction = nullptr;
    QAction* m_forwardAction = nullptr;
    QPushButton* m_splitButton = nullptr;
    FilePane* m_activePane = nullptr;
    QVector<Workspace> m_workspaces;
    bool m_restoring = false;

    void attachPane(FilePane* pane) {
        pane->setCallbacks([this](FilePane* active) {
            setActivePane(active);
        }, [this] {
            updateNavigationActions();
        });
    }

    void setActivePane(FilePane* active) {
        m_activePane = active;
        for (const auto& workspace : m_workspaces)
            for (auto* pane : workspace.panes) pane->setActive(pane == active);
        updateNavigationActions();
    }

    FilePane* currentPane() const {
        const auto index = m_pages->currentIndex();
        if (index < 0 || index >= m_workspaces.size()) return nullptr;
        const auto& panes = m_workspaces[index].panes;
        if (panes.contains(m_activePane)) return m_activePane;
        return panes.isEmpty() ? nullptr : panes.first();
    }

    void updateNavigationActions() {
        auto* pane = currentPane();
        if (m_backAction) m_backAction->setEnabled(pane && pane->canGoBack());
        if (m_forwardAction) m_forwardAction->setEnabled(pane && pane->canGoForward());
    }

    static PaneState defaultPane(const QString& home) {
        PaneState pane;
        pane.paths = {home};
        return pane;
    }

    void loadSettings(const QString& home) {
        m_restoring = true;
        QSettings settings;
        const auto document = QJsonDocument::fromJson(settings.value("uiState").toByteArray());
        const auto root = document.object();
        const auto workspaceArray = root.value("workspaces").toArray();
        for (const auto& workspaceValue : workspaceArray) {
            const auto object = workspaceValue.toObject();
            const auto name = object.value("name").toString();
            if (name.isEmpty()) continue;
            const auto icon = object.value("icon").toString(QStringLiteral("◫"));
            const auto orientation = object.value("orientation").toInt(static_cast<int>(Qt::Horizontal)) == static_cast<int>(Qt::Vertical)
                ? Qt::Vertical : Qt::Horizontal;
            QVector<PaneState> panes;
            for (const auto& paneValue : object.value("panes").toArray()) {
                const auto paneObject = paneValue.toObject();
                PaneState pane;
                for (const auto& path : paneObject.value("paths").toArray()) {
                    const auto value = path.toString();
                    if (!value.isEmpty()) pane.paths.append(value);
                }
                for (const auto& path : paneObject.value("lockedPaths").toArray())
                    if (path.isString()) pane.lockedPaths.append(path.toString());
                for (const auto& filter : paneObject.value("filters").toArray()) pane.filters.append(filter.toString());
                pane.currentTab = paneObject.value("currentTab").toInt(0);
                panes.append(pane);
            }
            if (panes.isEmpty()) panes.append(defaultPane(home));
            QList<int> sizes;
            for (const auto& size : object.value("sizes").toArray()) sizes.append(size.toInt());
            const auto visiblePanes = qBound(1, object.value("visiblePanes").toInt(panes.size()), panes.size());
            addWorkspace(name, icon, orientation, panes, sizes, false, visiblePanes);
        }

        if (m_workspaces.isEmpty()) {
            addWorkspace(tr("Home"), QStringLiteral("⌂"), Qt::Horizontal,
                         {defaultPane(home)}, {}, false);
        }
        const auto current = qBound(0, root.value("currentWorkspace").toInt(0), static_cast<int>(m_workspaces.size()) - 1);
        selectWorkspace(current, false);
        m_restoring = false;
    }

    void addWorkspace(const QString& name, const QString& icon, Qt::Orientation orientation,
                      const QVector<PaneState>& paneStates, const QList<int>& sizes, bool select,
                      int visiblePaneCount = -1) {
        Workspace workspace;
        workspace.name = name;
        workspace.icon = icon;
        workspace.visiblePaneCount = visiblePaneCount < 0 ? qMin(2, paneStates.size()) : qBound(1, visiblePaneCount, qMax(1, paneStates.size()));
        workspace.savedSplitSizes = sizes;
        workspace.page = new QWidget(m_pages);
        auto* pageLayout = new QVBoxLayout(workspace.page);
        pageLayout->setContentsMargins(0, 0, 0, 0);
        workspace.splitter = new QSplitter(orientation, workspace.page);
        workspace.splitter->setChildrenCollapsible(false);
        for (const auto& paneState : paneStates) {
            const auto initialPath = !paneState.paths.isEmpty() && QFileInfo(paneState.paths.first()).isDir()
                ? paneState.paths.first() : QDir::homePath();
            auto* pane = new FilePane(initialPath, paneState.paths, paneState.lockedPaths, paneState.filters, paneState.currentTab,
                                      [this] { if (!m_restoring) saveSettings(); updateStatus(); }, workspace.splitter);
            attachPane(pane);
            workspace.splitter->addWidget(pane);
            workspace.panes.append(pane);
            workspace.splitter->setStretchFactor(workspace.panes.size() - 1, 1);
        }
        for (int paneIndex = workspace.visiblePaneCount; paneIndex < workspace.panes.size(); ++paneIndex)
            workspace.panes[paneIndex]->hide();
        pageLayout->addWidget(workspace.splitter);
        workspace.button = new QToolButton(m_workspaceTabsWidget);
        workspace.button->setText(name);
        workspace.button->setIcon(workspaceTabIcon(icon));
        workspace.button->setIconSize(QSize(18, 18));
        workspace.button->setToolButtonStyle(Qt::ToolButtonTextBesideIcon);
        workspace.button->setMinimumWidth(150);
        workspace.button->setFixedHeight(36);
        workspace.button->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
        workspace.button->setCheckable(true);
        workspace.button->setProperty("workspaceTab", true);
        workspace.button->setAcceptDrops(true);
        workspace.button->installEventFilter(this);
        workspace.button->setContextMenuPolicy(Qt::CustomContextMenu);
        workspace.button->setStyleSheet("QToolButton { color: #aab4c2; background: #171c24; border: 1px solid #303946; border-radius: 6px; padding: 5px 10px; font-size: 11pt; } QToolButton:hover { background: #222a34; } QToolButton:checked { color: #edf2f8; background: #27384c; border-color: #5d82b1; }");
        const auto pageIndex = m_pages->addWidget(workspace.page);
        m_workspaces.append(workspace);
        if (!m_activePane && !workspace.panes.isEmpty()) m_activePane = workspace.panes.first();
        m_workspaceTabsLayout->insertWidget(m_workspaceTabsLayout->count() - 1, workspace.button);
        connectWorkspaceButton(workspace.button);
        if (select) selectWorkspace(pageIndex);

        if (!sizes.isEmpty()) {
            QTimer::singleShot(0, workspace.splitter, [splitter = workspace.splitter, sizes] {
                if (splitter->count() == sizes.size()) splitter->setSizes(sizes);
            });
        }
        if (!m_restoring) saveSettings();
    }

    void selectWorkspace(int index, bool persist = true) {
        if (index < 0 || index >= m_workspaces.size()) return;
        m_pages->setCurrentIndex(index);
        setActivePane(m_workspaces[index].panes.isEmpty() ? nullptr : m_workspaces[index].panes.first());
        for (int i = 0; i < m_workspaces.size(); ++i) m_workspaces[i].button->setChecked(i == index);
        updateStatus();
        if (persist && !m_restoring) saveSettings();
    }

    void reorderWorkspace(int from, int insertionIndex) {
        if (from < 0 || from >= m_workspaces.size()) return;
        auto* currentPage = m_pages->currentWidget();
        auto workspace = m_workspaces.takeAt(from);
        if (insertionIndex > from) --insertionIndex;
        insertionIndex = qBound(0, insertionIndex, m_workspaces.size());
        m_workspaces.insert(insertionIndex, workspace);
        for (int i = 0; i < m_workspaces.size(); ++i) {
            m_workspaceTabsLayout->removeWidget(m_workspaces[i].button);
            m_workspaceTabsLayout->insertWidget(i, m_workspaces[i].button);
            m_pages->insertWidget(i, m_workspaces[i].page);
        }
        if (currentPage) m_pages->setCurrentWidget(currentPage);
        saveSettings();
    }

    void renameWorkspace(int index, const QPoint& position) {
        if (index < 0 || index >= m_workspaces.size()) return;
        auto& workspace = m_workspaces[index];
        QMenu menu(workspace.button);
        auto* renameAction = menu.addAction(tr("名前を変更"));
        auto* deleteAction = menu.addAction(tr("削除"));
        if (m_workspaces.size() <= 1) deleteAction->setEnabled(false);
        auto* chosen = menu.exec(workspace.button->mapToGlobal(position));
        if (chosen == deleteAction) {
            auto* button = workspace.button;
            QTimer::singleShot(0, this, [this, button] {
                for (int current = 0; current < m_workspaces.size(); ++current) {
                    if (m_workspaces[current].button == button) {
                        deleteWorkspace(current);
                        return;
                    }
                }
            });
            return;
        }
        if (chosen != renameAction) return;
        bool accepted = false;
        const auto name = QInputDialog::getText(this, tr("メインタブ名を変更"), tr("名前"),
                                                QLineEdit::Normal, workspace.name, &accepted).trimmed();
        if (!accepted || name.isEmpty()) return;
        workspace.name = name;
        workspace.button->setText(name);
        saveSettings();
    }

    void connectWorkspaceButton(QToolButton* button) {
        connect(button, &QToolButton::clicked, this, [this, button] {
            for (int index = 0; index < m_workspaces.size(); ++index)
                if (m_workspaces[index].button == button) { selectWorkspace(index); return; }
        });
        connect(button, &QWidget::customContextMenuRequested, this, [this, button](const QPoint& position) {
            for (int index = 0; index < m_workspaces.size(); ++index)
                if (m_workspaces[index].button == button) { renameWorkspace(index, position); return; }
        });
    }

    void deleteWorkspace(int index) {
        if (m_workspaces.size() <= 1 || index < 0 || index >= m_workspaces.size()) return;
        const int currentIndex = m_pages->currentIndex();
        auto workspace = m_workspaces.takeAt(index);
        if (workspace.panes.contains(m_activePane)) m_activePane = nullptr;
        m_workspaceTabsLayout->removeWidget(workspace.button);
        m_pages->removeWidget(workspace.page);
        workspace.button->deleteLater();
        workspace.page->deleteLater();
        const int nextIndex = qBound(0, currentIndex > index ? currentIndex - 1 : currentIndex,
                                     static_cast<int>(m_workspaces.size()) - 1);
        selectWorkspace(nextIndex);
        saveSettings();
    }

    void setSplitOrientation(Qt::Orientation orientation) {
        const auto index = m_pages->currentIndex();
        if (index < 0 || index >= m_workspaces.size()) return;
        auto& workspace = m_workspaces[index];
        workspace.splitter->setOrientation(orientation);
        if (workspace.panes.isEmpty()) return;
        if (workspace.panes.size() == 1) {
            const auto path = workspace.panes.first()->currentPath();
            PaneState pane;
            pane.paths = {path};
            auto* second = new FilePane(path, pane.paths, pane.lockedPaths, pane.filters, 0,
                                        [this] { if (!m_restoring) saveSettings(); updateStatus(); }, workspace.splitter);
            attachPane(second);
            workspace.splitter->addWidget(second);
            workspace.panes.append(second);
            workspace.splitter->setStretchFactor(1, 1);
        }
        workspace.visiblePaneCount = workspace.panes.size();
        for (int paneIndex = 0; paneIndex < workspace.panes.size(); ++paneIndex) {
            workspace.panes[paneIndex]->show();
        }
        if (workspace.panes.size() > 1 && !workspace.savedSplitSizes.isEmpty()) {
            const auto sizes = workspace.savedSplitSizes;
            QTimer::singleShot(0, workspace.splitter, [splitter = workspace.splitter, sizes] {
                if (splitter->count() == sizes.size()) splitter->setSizes(sizes);
            });
        }
        if (!workspace.panes.contains(m_activePane) || !m_activePane->isVisible()) setActivePane(workspace.panes.first());
        saveSettings();
        updateStatus();
        updateNavigationActions();
    }

    void clearSplit() {
        const auto index = m_pages->currentIndex();
        if (index < 0 || index >= m_workspaces.size()) return;
        auto& workspace = m_workspaces[index];
        if (workspace.visiblePaneCount > 1) workspace.savedSplitSizes = workspace.splitter->sizes();
        if (workspace.panes.size() > 1) workspace.panes.last()->hide();
        workspace.visiblePaneCount = 1;
        setActivePane(workspace.panes.isEmpty() ? nullptr : workspace.panes.first());
        saveSettings();
        updateStatus();
    }

    void updateStatus() {
        if (m_workspaces.isEmpty()) return;
        const auto& workspace = m_workspaces[m_pages->currentIndex()];
        updateSplitButton(workspace.visiblePaneCount);
        const auto paneLabel = workspace.visiblePaneCount > 1 ? tr("2 ペイン表示") : tr("1 ペイン表示");
        const auto direction = workspace.splitter->orientation() == Qt::Horizontal ? tr("左右") : tr("上下");
        auto* pane = currentPane();
        const auto countLabel = tr("%1 ファイル").arg(pane ? pane->fileCount() : 0);
        statusBar()->showMessage(paneLabel + (workspace.visiblePaneCount > 1 ? QStringLiteral("（") + direction + QStringLiteral("）") : QString{})
                                 + QStringLiteral("　|　") + countLabel
                                 + tr("　|　フォルダーをダブルクリック　右クリック: アプリメニュー / Shift+右クリック: Windows Shell"));
    }

    void updateSplitButton(int paneCount) {
        if (!m_splitButton) return;
        m_splitButton->setText(tr("分割 %1").arg(paneCount));
        m_splitButton->setIcon(splitIndicatorIcon(paneCount));
    }

    QJsonObject workspaceConfig() {
        saveSettings();
        QSettings settings;
        const auto document = QJsonDocument::fromJson(settings.value("uiState").toByteArray());
        return document.object();
    }

    void exportWorkspaceConfig() {
        const auto path = QFileDialog::getSaveFileName(this, tr("構成をエクスポート"),
                                                       QDir::home().filePath("LightweightFileManager-layout.json"),
                                                       tr("JSON ファイル (*.json)"));
        if (path.isEmpty()) return;
        QFile file(path);
        if (!file.open(QIODevice::WriteOnly | QIODevice::Truncate) ||
            file.write(QJsonDocument(workspaceConfig()).toJson(QJsonDocument::Indented)) < 0) {
            QMessageBox::warning(this, tr("エクスポートできません"), tr("ファイルに構成を書き込めませんでした。"));
            return;
        }
        statusBar()->showMessage(tr("構成をエクスポートしました"), 3000);
    }

    void importWorkspaceConfig() {
        const auto path = QFileDialog::getOpenFileName(this, tr("構成をインポート"), QDir::homePath(),
                                                       tr("JSON ファイル (*.json)"));
        if (path.isEmpty()) return;
        QFile file(path);
        if (!file.open(QIODevice::ReadOnly)) {
            QMessageBox::warning(this, tr("インポートできません"), tr("ファイルを読み込めませんでした。"));
            return;
        }
        QJsonParseError parseError;
        const auto document = QJsonDocument::fromJson(file.readAll(), &parseError);
        const auto root = document.object();
        const auto workspaceArray = root.value("workspaces").toArray();
        if (parseError.error != QJsonParseError::NoError || !document.isObject() || workspaceArray.isEmpty()) {
            QMessageBox::warning(this, tr("インポートできません"), tr("有効なタブ構成 JSON ではありません。"));
            return;
        }
        for (const auto& value : workspaceArray) {
            if (!value.isObject() || value.toObject().value("name").toString().trimmed().isEmpty()) {
                QMessageBox::warning(this, tr("インポートできません"), tr("タブ名がない構成が含まれています。"));
                return;
            }
        }

        m_restoring = true;
        while (!m_workspaces.isEmpty()) {
            auto workspace = m_workspaces.takeLast();
            m_workspaceTabsLayout->removeWidget(workspace.button);
            m_pages->removeWidget(workspace.page);
            delete workspace.button;
            delete workspace.page;
        }
        m_activePane = nullptr;
        const auto home = QDir::homePath();
        for (const auto& value : workspaceArray) {
            const auto object = value.toObject();
            QVector<PaneState> panes;
            for (const auto& paneValue : object.value("panes").toArray()) {
                const auto paneObject = paneValue.toObject();
                PaneState pane;
                for (const auto& entry : paneObject.value("paths").toArray())
                    if (entry.isString() && !entry.toString().isEmpty()) pane.paths.append(entry.toString());
                for (const auto& entry : paneObject.value("lockedPaths").toArray())
                    if (entry.isString()) pane.lockedPaths.append(entry.toString());
                for (const auto& entry : paneObject.value("filters").toArray()) pane.filters.append(entry.toString());
                pane.currentTab = paneObject.value("currentTab").toInt(0);
                panes.append(pane);
            }
            if (panes.isEmpty()) panes.append(defaultPane(home));
            while (panes.size() > 2) panes.removeLast();
            QList<int> sizes;
            for (const auto& entry : object.value("sizes").toArray()) sizes.append(entry.toInt());
            const auto orientation = object.value("orientation").toInt(static_cast<int>(Qt::Horizontal)) == static_cast<int>(Qt::Vertical)
                ? Qt::Vertical : Qt::Horizontal;
            const auto visiblePanes = qBound(1, object.value("visiblePanes").toInt(panes.size()), panes.size());
            addWorkspace(object.value("name").toString().trimmed(),
                         object.value("icon").toString(QStringLiteral("◫")),
                         orientation, panes, sizes, false, visiblePanes);
        }
        m_restoring = false;
        const auto current = qBound(0, root.value("currentWorkspace").toInt(0), m_workspaces.size() - 1);
        selectWorkspace(current, false);
        saveSettings();
    }

    void saveSettings() {
        if (m_restoring || m_workspaces.isEmpty()) return;
        QJsonArray workspaceArray;
        for (const auto& workspace : m_workspaces) {
            QJsonObject object;
            object.insert("name", workspace.name);
            object.insert("icon", workspace.icon);
            object.insert("orientation", static_cast<int>(workspace.splitter->orientation()));
            object.insert("visiblePanes", workspace.visiblePaneCount);
            QJsonArray paneArray;
            for (const auto* pane : workspace.panes) {
                QJsonObject paneObject;
                QJsonArray paths;
                for (const auto& path : pane->locationPaths()) paths.append(path);
                paneObject.insert("paths", paths);
                QJsonArray lockedPaths;
                for (const auto& path : pane->lockedLocationPaths()) lockedPaths.append(path);
                paneObject.insert("lockedPaths", lockedPaths);
                QJsonArray filters;
                for (const auto& filter : pane->locationFilters()) filters.append(filter);
                paneObject.insert("filters", filters);
                paneObject.insert("currentTab", pane->selectedTab());
                paneArray.append(paneObject);
            }
            object.insert("panes", paneArray);
            QJsonArray sizes;
            const auto storedSizes = workspace.visiblePaneCount > 1 ? workspace.splitter->sizes() : workspace.savedSplitSizes;
            for (const auto size : storedSizes) sizes.append(size);
            object.insert("sizes", sizes);
            workspaceArray.append(object);
        }
        QJsonObject root;
        root.insert("workspaces", workspaceArray);
        root.insert("currentWorkspace", m_pages->currentIndex());
        QSettings settings;
        settings.setValue("uiState", QJsonDocument(root).toJson(QJsonDocument::Compact));
        settings.sync();
    }
};
} // namespace

int main(int argc, char* argv[]) {
    QApplication app(argc, argv);
    QApplication::setOrganizationName("LightweightFileManager");
    QApplication::setApplicationName("LightweightFileManager");
    app.setWindowIcon(applicationIcon());
    MainWindow window;
    window.show();
    return app.exec();
}

