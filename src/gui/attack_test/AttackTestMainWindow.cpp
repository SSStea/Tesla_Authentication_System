#include "AttackTestMainWindow.h"
#include "gui/shared/MessageDisplay.h"

#include <QAbstractItemView>
#include <QApplication>
#include <QButtonGroup>
#include <QDateTime>
#include <QFormLayout>
#include <QHeaderView>
#include <QLabel>
#include <QLineEdit>
#include <QMessageBox>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QScrollBar>
#include <QSpinBox>
#include <QStyledItemDelegate>
#include <QStatusBar>
#include <QTabWidget>
#include <QTableWidget>
#include <QTableWidgetItem>
#include <QVBoxLayout>

namespace
{
QString strMessagePreview(
    const QString& strFullHex,
    std::uint32_t u32MessageByteCount
)
{
    const QByteArray arrMessage = QByteArray::fromHex(strFullHex.toLatin1());

    // 长度未到时，只预览可读的 UTF-8 文本。推测的长度不写回记录。
    if (u32MessageByteCount == 0)
    {
        const qsizetype nTextBytes = arrMessage.indexOf('\0');
        if (nTextBytes <= 0)
        {
            return strFullHex;
        }

        const QByteArray arrText = arrMessage.first(nTextBytes);
        if (!arrText.isValidUtf8())
        {
            return strFullHex;
        }
        for (const uint uCodePoint : QString::fromUtf8(arrText).toUcs4())
        {
            if (!QChar::isPrint(uCodePoint) && !QChar::isSpace(uCodePoint))
            {
                return strFullHex;
            }
        }
        u32MessageByteCount = static_cast<std::uint32_t>(nTextBytes);
    }

    const qsizetype nDisplayBytes = tesla::gui::nMessageDisplayByteCount(
        arrMessage, u32MessageByteCount
    );
    return strFullHex.left(nDisplayBytes * 2);
}

QString strMessageToolTip(
    const QString& strFullHex,
    const QString& strVisibleHex,
    std::uint32_t u32MessageByteCount
)
{
    const qsizetype nHiddenBytes = (strFullHex.size() - strVisibleHex.size()) / 2;
    if (nHiddenBytes > 0)
    {
        return (u32MessageByteCount == 0
            ? QStringLiteral("长度待确认，按文本预览折叠了末尾 %1 字节的零。完整 Message：%2")
            : QStringLiteral("已隐藏 %1 字节尾部补零。完整 Message：%2"))
            .arg(nHiddenBytes).arg(strFullHex);
    }
    if (u32MessageByteCount > 0 && u32MessageByteCount < tesla::protocol::BINARY_BLOCK_SIZE)
    {
        return QStringLiteral("填充区存在非零字节，已展开完整 Message：%1").arg(strFullHex);
    }
    return strFullHex;
}

class MessageEditDelegate final : public QStyledItemDelegate
{
public:
    explicit MessageEditDelegate(QObject* pParent)
        : QStyledItemDelegate(pParent)
    {
    }

    void setEditorData(QWidget* pEditor, const QModelIndex& idxMessage) const override
    {
        const QString strVisibleHex = idxMessage.data(Qt::DisplayRole).toString();
        QLineEdit*    pLineEdit = qobject_cast<QLineEdit*>(pEditor);
        pLineEdit->setInputMask(QStringLiteral(">") + QString(strVisibleHex.size(), 'H'));
        pLineEdit->setText(strVisibleHex);
        pLineEdit->setToolTip(QStringLiteral("请保留 %1 个十六进制字符，填充区无需编辑。")
            .arg(strVisibleHex.size()));
    }

    void setModelData(
        QWidget* pEditor,
        QAbstractItemModel* pModel,
        const QModelIndex& idxMessage
    ) const override
    {
        const QLineEdit* pLineEdit = qobject_cast<QLineEdit*>(pEditor);
        if (!pLineEdit->hasAcceptableInput())
        {
            return;
        }

        // 只替换可见部分，保留原有填充和本次编辑的字节边界。
        const QString strEditedHex = pLineEdit->text();
        QString       strFullHex = idxMessage.data(Qt::UserRole).toString();
        strFullHex.replace(0, strEditedHex.size(), strEditedHex);

        const std::uint32_t u32MessageByteCount = idxMessage.data(Qt::UserRole + 1).toUInt();
        const QString       strVisibleHex = u32MessageByteCount == 0
            ? strEditedHex : strMessagePreview(strFullHex, u32MessageByteCount);
        pModel->setItemData(idxMessage, {
            {Qt::DisplayRole, strVisibleHex},
            {Qt::UserRole, strFullHex},
            {Qt::ToolTipRole, strMessageToolTip(strFullHex, strVisibleHex, u32MessageByteCount)}
        });
    }
};

QTableWidgetItem* pReadOnlyItem(const QString& strText)
{
    QTableWidgetItem* pItem = new QTableWidgetItem(strText);
    pItem->setFlags(pItem->flags() & ~Qt::ItemIsEditable);
    return pItem;
}
}

AttackTestMainWindow::AttackTestMainWindow(
    std::uint16_t u16DiscoveryPort,
    std::uint16_t u16MulticastPort,
    QWidget* pParent
)
    : QMainWindow(pParent),
      m_ctlNetwork(
          u16DiscoveryPort,
          QStringLiteral("239.10.10.10"),
          u16MulticastPort,
          nullptr
      ),
      m_pMessageConflictButton(nullptr),
      m_pDelayedDuplicateButton(nullptr),
      m_pDatagramTable(nullptr),
      m_pBroadcastButton(nullptr),
      m_pRateSpin(nullptr),
      m_pDurationSpin(nullptr),
      m_pDatagramBytesSpin(nullptr),
      m_pHighRateStartButton(nullptr),
      m_pHighRateStopButton(nullptr),
      m_pHighRateStateLabel(nullptr),
      m_pLogEdit(nullptr),
      m_bRecordRefreshPending(false)
{
    setWindowTitle(QStringLiteral("TESLA 攻击测试端"));
    resize(1180, 760);

    QWidget* pCentralWidget = new QWidget(this);
    QVBoxLayout* pRootLayout = new QVBoxLayout(pCentralWidget);
    QLabel* pTitleLabel = new QLabel(
        QStringLiteral("无人机传输认证系统 · 攻击测试"),
        pCentralWidget
    );
    pTitleLabel->setObjectName(QStringLiteral("titleLabel"));
    pRootLayout->addWidget(pTitleLabel);

    QTabWidget* pTabs = new QTabWidget(pCentralWidget);
    pTabs->addTab(pCreateDatagramPage(), QStringLiteral("报文监听"));
    pTabs->addTab(pCreateHighRatePage(), QStringLiteral("Dos"));
    pTabs->addTab(pCreateLogPage(), QStringLiteral("日志"));
    pRootLayout->addWidget(pTabs, 1);
    setCentralWidget(pCentralWidget);

    connect(
        &m_ctlNetwork,
        &AttackTestNetworkController::recordsChanged,
        this,
        &AttackTestMainWindow::refreshRecords
    );
    connect(
        &m_ctlNetwork,
        &AttackTestNetworkController::roundChanged,
        this,
        &AttackTestMainWindow::resetRoundRecords
    );
    connect(
        &m_ctlNetwork,
        &AttackTestNetworkController::stateChanged,
        this,
        &AttackTestMainWindow::refreshHighRateControls
    );
    connect(
        &m_ctlNetwork,
        &AttackTestNetworkController::logMessage,
        this,
        &AttackTestMainWindow::appendLog
    );

    applyStyle();
    if (!m_ctlNetwork.bStart())
    {
        appendLog(QStringLiteral("攻击测试端启动失败"));
    }
    else
    {
        statusBar()->showMessage(
            QStringLiteral("后台发现已启动，本地地址：%1")
                .arg(m_ctlNetwork.strLocalIpv4Address())
        );
    }
    refreshHighRateControls();
}

QWidget* AttackTestMainWindow::pCreateDatagramPage()
{
    QWidget* pPage = new QWidget(this);
    QVBoxLayout* pLayout = new QVBoxLayout(pPage);

    QHBoxLayout* pModeLayout = new QHBoxLayout();
    QLabel* pModeLabel = new QLabel(QStringLiteral("广播方式"), pPage);
    m_pMessageConflictButton = new QPushButton(
        QStringLiteral("篡改"),
        pPage
    );
    m_pDelayedDuplicateButton = new QPushButton(
        QStringLiteral("重放"),
        pPage
    );
    m_pMessageConflictButton->setCheckable(true);
    m_pDelayedDuplicateButton->setCheckable(true);
    m_pMessageConflictButton->setChecked(true);
    m_pMessageConflictButton->setObjectName(QStringLiteral("modeButton"));
    m_pDelayedDuplicateButton->setObjectName(QStringLiteral("modeButton"));
    QButtonGroup* pModeGroup = new QButtonGroup(pPage);
    pModeGroup->setExclusive(true);
    pModeGroup->addButton(m_pMessageConflictButton);
    pModeGroup->addButton(m_pDelayedDuplicateButton);
    pModeLayout->addWidget(pModeLabel);
    pModeLayout->addWidget(m_pMessageConflictButton);
    pModeLayout->addWidget(m_pDelayedDuplicateButton);
    pModeLayout->addStretch(1);
    pLayout->addLayout(pModeLayout);

    QLabel* pHintLabel = new QLabel(
        QStringLiteral(
            "篡改模式下双击 Message 可编辑显示的字节。请保持原长度，无需填写补零。悬停可查看完整 32 字节。"
        ),
        pPage
    );
    pHintLabel->setObjectName(QStringLiteral("hintLabel"));
    pLayout->addWidget(pHintLabel);

    m_pDatagramTable = new QTableWidget(0, 3, pPage);
    MessageEditDelegate* pMessageDelegate = new MessageEditDelegate(m_pDatagramTable);
    m_pDatagramTable->setItemDelegateForColumn(2, pMessageDelegate);
    m_pDatagramTable->setHorizontalHeaderLabels({
        QStringLiteral("时间"),
        QStringLiteral("Sender"),
        QStringLiteral("Message")
    });
    m_pDatagramTable->horizontalHeader()->setSectionResizeMode(
        QHeaderView::Stretch
    );
    m_pDatagramTable->verticalHeader()->setVisible(false);
    m_pDatagramTable->setSelectionBehavior(QAbstractItemView::SelectRows);
    m_pDatagramTable->setSelectionMode(QAbstractItemView::SingleSelection);
    m_pDatagramTable->setVerticalScrollMode(QAbstractItemView::ScrollPerItem);
    m_pDatagramTable->setAlternatingRowColors(true);
    pLayout->addWidget(m_pDatagramTable, 1);

    m_pBroadcastButton = new QPushButton(QStringLiteral("广播"), pPage);
    m_pBroadcastButton->setObjectName(QStringLiteral("primaryButton"));
    pLayout->addWidget(m_pBroadcastButton);

    connect(
        m_pMessageConflictButton,
        &QPushButton::toggled,
        this,
        &AttackTestMainWindow::refreshMode
    );
    connect(
        m_pBroadcastButton,
        &QPushButton::clicked,
        this,
        &AttackTestMainWindow::broadcastSelected
    );
    connect(
        pMessageDelegate,
        &QAbstractItemDelegate::closeEditor,
        this,
        [this]()
        {
            // 提交和取消编辑都要补上编辑期间到达的记录及有效长度。
            if (m_bRecordRefreshPending)
            {
                refreshRecords();
            }
        },
        Qt::QueuedConnection
    );
    return pPage;
}

QWidget* AttackTestMainWindow::pCreateHighRatePage()
{
    QWidget* pPage = new QWidget(this);
    QVBoxLayout* pLayout = new QVBoxLayout(pPage);
    QFormLayout* pForm = new QFormLayout();

    m_pRateSpin = new QSpinBox(pPage);
    m_pRateSpin->setRange(1, 500000);
    m_pRateSpin->setValue(10000);
    m_pRateSpin->setButtonSymbols(QAbstractSpinBox::NoButtons);
    pForm->addRow(QStringLiteral("每秒报文数"), m_pRateSpin);

    m_pDurationSpin = new QSpinBox(pPage);
    m_pDurationSpin->setRange(1, 3600000);
    m_pDurationSpin->setValue(10000);
    m_pDurationSpin->setSuffix(QStringLiteral(" ms"));
    m_pDurationSpin->setButtonSymbols(QAbstractSpinBox::NoButtons);
    pForm->addRow(QStringLiteral("持续时间"), m_pDurationSpin);

    m_pDatagramBytesSpin = new QSpinBox(pPage);
    m_pDatagramBytesSpin->setRange(1, 1400);
    m_pDatagramBytesSpin->setValue(64);
    m_pDatagramBytesSpin->setSuffix(QStringLiteral(" B"));
    m_pDatagramBytesSpin->setButtonSymbols(QAbstractSpinBox::NoButtons);
    pForm->addRow(QStringLiteral("单条长度"), m_pDatagramBytesSpin);
    pLayout->addLayout(pForm);

    m_pHighRateStateLabel = new QLabel(QStringLiteral("状态：未运行"), pPage);
    pLayout->addWidget(m_pHighRateStateLabel);

    QHBoxLayout* pButtonLayout = new QHBoxLayout();
    m_pHighRateStartButton = new QPushButton(QStringLiteral("开始广播"), pPage);
    m_pHighRateStopButton = new QPushButton(QStringLiteral("停止"), pPage);
    m_pHighRateStartButton->setObjectName(QStringLiteral("primaryButton"));
    pButtonLayout->addWidget(m_pHighRateStartButton);
    pButtonLayout->addWidget(m_pHighRateStopButton);
    pButtonLayout->addStretch(1);
    pLayout->addLayout(pButtonLayout);
    pLayout->addStretch(1);

    connect(
        m_pHighRateStartButton,
        &QPushButton::clicked,
        this,
        &AttackTestMainWindow::startHighRateTraffic
    );
    connect(
        m_pHighRateStopButton,
        &QPushButton::clicked,
        &m_ctlNetwork,
        &AttackTestNetworkController::stopHighRateTraffic
    );
    return pPage;
}

QWidget* AttackTestMainWindow::pCreateLogPage()
{
    QWidget* pPage = new QWidget(this);
    QVBoxLayout* pLayout = new QVBoxLayout(pPage);
    m_pLogEdit = new QPlainTextEdit(pPage);
    m_pLogEdit->setReadOnly(true);
    m_pLogEdit->setMaximumBlockCount(3000);
    pLayout->addWidget(m_pLogEdit);
    return pPage;
}

void AttackTestMainWindow::resetRoundRecords()
{
    m_bRecordRefreshPending = false;
    m_pDatagramTable->setRowCount(0);
}

void AttackTestMainWindow::refreshRecords()
{
    QWidget* pFocusedWidget = QApplication::focusWidget();
    if (qobject_cast<QLineEdit*>(pFocusedWidget) != nullptr
        && m_pDatagramTable->isAncestorOf(pFocusedWidget))
    {
        m_bRecordRefreshPending = true;
        return;
    }

    m_bRecordRefreshPending = false;
    const QVector<AttackDatagramRecord> vecRecords = m_ctlNetwork.vecRecordSnapshot();
    const int                          nRecordCount = static_cast<int>(vecRecords.size());
    const int                          nTopRow = m_pDatagramTable->verticalScrollBar()->value();

    // 缓存满后只移除已淘汰的行，保留其余行及选中状态。
    int nRemovedRows = 0;
    while (nRemovedRows < m_pDatagramTable->rowCount())
    {
        const qulonglong u64RecordId = m_pDatagramTable->item(nRemovedRows, 0)
            ->data(Qt::UserRole).toULongLong();
        if (!vecRecords.isEmpty() && u64RecordId == vecRecords.first().u64RecordId())
        {
            break;
        }
        ++nRemovedRows;
    }
    if (nRemovedRows > 0)
    {
        if (m_pDatagramTable->currentRow() < nRemovedRows)
        {
            m_pDatagramTable->setCurrentItem(nullptr);
        }
        m_pDatagramTable->model()->removeRows(0, nRemovedRows);
        m_pDatagramTable->verticalScrollBar()->setValue(nTopRow - nRemovedRows);
    }

    const int nExistingRows = m_pDatagramTable->rowCount();
    m_pDatagramTable->setRowCount(nRecordCount);
    for (int nRow = nExistingRows; nRow < nRecordCount; ++nRow)
    {
        const AttackDatagramRecord& recDatagram = vecRecords[nRow];
        QTableWidgetItem*           pTimeItem = pReadOnlyItem(
            QDateTime::fromMSecsSinceEpoch(
                static_cast<qint64>(
                    recDatagram.u64CaptureTimestampMilliseconds()
                )
            ).toString(QStringLiteral("HH:mm:ss.zzz"))
        );
        pTimeItem->setData(
            Qt::UserRole,
            QVariant::fromValue<qulonglong>(recDatagram.u64RecordId())
        );
        m_pDatagramTable->setItem(nRow, 0, pTimeItem);
        m_pDatagramTable->setItem(
            nRow,
            1,
            pReadOnlyItem(recDatagram.strSenderAddress())
        );
    }

    // 一次刷新可能同时追加报文和补齐旧报文的有效长度。
    for (int nRow = 0; nRow < nRecordCount; ++nRow)
    {
        const AttackDatagramRecord& recDatagram = vecRecords[nRow];
        const std::uint32_t         u32MessageByteCount = recDatagram.u32MessageByteCount();
        const bool                  bNewRow = nRow >= nExistingRows;
        QTableWidgetItem*           pMessageItem = bNewRow
            ? new QTableWidgetItem() : m_pDatagramTable->item(nRow, 2);
        if (bNewRow)
        {
            pMessageItem->setData(Qt::UserRole, recDatagram.strMessageHex());
            pMessageItem->setFlags(pMessageItem->flags().setFlag(
                Qt::ItemIsEditable, m_pMessageConflictButton->isChecked()
            ));
        }
        else if (pMessageItem->data(Qt::UserRole + 1).toUInt() == u32MessageByteCount)
        {
            continue;
        }

        // 已有单元格的 UserRole 保存完整内容，包括用户已提交的编辑。
        const QString strFullHex = pMessageItem->data(Qt::UserRole).toString();
        const QString strPreview = strMessagePreview(strFullHex, u32MessageByteCount);
        pMessageItem->setText(strPreview);
        pMessageItem->setData(Qt::UserRole + 1, u32MessageByteCount);
        pMessageItem->setToolTip(strMessageToolTip(strFullHex, strPreview, u32MessageByteCount));
        if (bNewRow)
        {
            m_pDatagramTable->setItem(nRow, 2, pMessageItem);
        }
    }
}

void AttackTestMainWindow::refreshMode()
{
    const bool bEditable = m_pMessageConflictButton->isChecked();
    for (int nRow = 0; nRow < m_pDatagramTable->rowCount(); ++nRow)
    {
        QTableWidgetItem* pMessageItem = m_pDatagramTable->item(nRow, 2);
        pMessageItem->setFlags(pMessageItem->flags().setFlag(Qt::ItemIsEditable, bEditable));
    }
}

void AttackTestMainWindow::broadcastSelected()
{
    const int nRow = m_pDatagramTable->currentRow();
    if (nRow < 0)
    {
        QMessageBox::information(this, QStringLiteral("提示"),
            QStringLiteral("请先选择一条报文"));
        return;
    }

    const std::uint64_t u64RecordId = m_pDatagramTable->item(
        nRow,
        0
    )->data(Qt::UserRole).toULongLong();
    QString strError;
    bool bSent = false;
    if (m_pMessageConflictButton->isChecked())
    {
        const QString strMessage = m_pDatagramTable->item(nRow, 2)
            ->data(Qt::UserRole).toString();
        bSent = m_ctlNetwork.bBroadcastMessageConflict(
            u64RecordId,
            strMessage,
            strError
        );
    }
    else
    {
        bSent = m_ctlNetwork.bBroadcastDelayedDuplicate(
            u64RecordId,
            strError
        );
    }

    if (!bSent)
    {
        QMessageBox::warning(this, QStringLiteral("广播失败"), strError);
    }
}

void AttackTestMainWindow::startHighRateTraffic()
{
    QString strError;
    if (!m_ctlNetwork.bStartHighRateTraffic(
            static_cast<std::uint32_t>(m_pRateSpin->value()),
            static_cast<std::uint32_t>(m_pDurationSpin->value()),
            static_cast<std::uint32_t>(m_pDatagramBytesSpin->value()),
            strError
        ))
    {
        QMessageBox::warning(this, QStringLiteral("无法开始"), strError);
    }
}

void AttackTestMainWindow::refreshHighRateControls()
{
    const bool bRunning = m_ctlNetwork.bHighRateTrafficRunning();
    m_pRateSpin->setEnabled(!bRunning);
    m_pDurationSpin->setEnabled(!bRunning);
    m_pDatagramBytesSpin->setEnabled(!bRunning);
    m_pHighRateStartButton->setEnabled(!bRunning);
    m_pHighRateStopButton->setEnabled(bRunning);
    m_pHighRateStateLabel->setText(
        bRunning ? QStringLiteral("状态：广播中")
                 : QStringLiteral("状态：未运行")
    );
}

void AttackTestMainWindow::appendLog(const QString& strMessage)
{
    m_pLogEdit->appendPlainText(
        QDateTime::currentDateTime().toString(QStringLiteral("HH:mm:ss.zzz "))
        + strMessage
    );
}

void AttackTestMainWindow::applyStyle()
{
    setStyleSheet(QStringLiteral(R"(
        QMainWindow, QWidget { background: #f7f9fc; color: #16324f; }
        QLabel#titleLabel { font-size: 22px; font-weight: 700; padding: 12px 4px; }
        QLabel#hintLabel { color: #5c7290; padding: 4px 0 8px 0; }
        QTabWidget::pane { border: 1px solid #d7e0ec; background: white; }
        QTabBar::tab {
            color: #475569;
            background: #eef3f9;
            border: 1px solid #d7e0ec;
            border-bottom: 0;
            border-top-left-radius: 4px;
            border-top-right-radius: 4px;
            padding: 6px 14px;
            margin-right: 2px;
        }
        QTabBar::tab:!selected:hover {
            color: #1d4ed8;
            background: #dbeafe;
        }
        QTabBar::tab:selected {
            color: white;
            background: #2563eb;
            border-color: #2563eb;
            font-weight: 600;
        }
        QTableWidget, QPlainTextEdit, QSpinBox {
            background: white; border: 1px solid #d7e0ec; border-radius: 4px;
        }
        QPushButton { min-height: 32px; padding: 0 18px; border: 1px solid #c8d4e3; border-radius: 5px; background: white; }
        QPushButton:hover {
            color: #1d4ed8;
            background: #dbeafe;
            border-color: #2563eb;
        }
        QPushButton:focus, QPushButton:pressed,
        QPushButton:checked, QPushButton#primaryButton {
            color: white;
            background: #2563eb;
            border-color: #2563eb;
        }
        QPushButton:disabled { color: #9aa8ba; background: #edf1f6; }
        QHeaderView::section { background: #eef3f9; border: 0; border-right: 1px solid #d7e0ec; padding: 7px; font-weight: 600; }
    )"));
}
