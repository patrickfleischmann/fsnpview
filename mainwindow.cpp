#include "mainwindow.h"
#include "./ui_mainwindow.h"
#include "networkfile.h"
#include "networklumped.h"
#include "networkitemmodel.h"
#include "qcustomplot.h"
#include "server.h"
#include "plotmanager.h"
#include "parameterstyledialog.h"
#include "cascadeio.h"
#include <QFileDialog>
#include <QMenuBar>
#include <QMenu>
#include <QToolBar>
#include <QFileInfo>
#include <QDragEnterEvent>
#include <QMimeData>
#include <QRegularExpression>
#include <QUrl>
#include <QMouseEvent>
#include <QScopedValueRollback>
#include <QCheckBox>
#include <QSet>
#include <QTableView>

#include <QItemSelectionModel>
#include <QAbstractItemModel>
#include <QSignalBlocker>
#include <QVariant>
#include <QHeaderView>
#include <QStandardItem>
#include <QWheelEvent>
#include <QStyledItemDelegate>
#include <QFont>
#include <QFontMetrics>
#include <QStyle>
#include <QApplication>
#include <QStringList>
#include <QLineEdit>

#include <QAbstractItemModel>
#include <QList>
#include <QSizePolicy>
#include <QScrollBar>
#include <QTimer>
#include <QStatusBar>
#include <QLabel>
#include <QPixmap>
#include <QSizeF>
#include <QHBoxLayout>
#include <QLayout>
#include <QShortcut>
#include <QKeySequence>
#include <QMessageBox>
#include <QDir>
#include <QWidget>

#include <algorithm>
#include <cmath>
#include <limits>
#include <utility>

namespace {

QStringList droppedTouchstoneFiles(const QMimeData *mimeData)
{
    static const QRegularExpression suffix(QStringLiteral("^s(?:[0-9]+|n)p$"),
                                           QRegularExpression::CaseInsensitiveOption);
    QStringList files;
    for (const QUrl &url : mimeData->urls()) {
        if (!url.isLocalFile())
            continue;
        const QFileInfo file(url.toLocalFile());
        if (suffix.match(file.suffix()).hasMatch() && file.isFile())
            files.append(file.filePath());
    }
    return files;
}

class SelectionBoldDelegate : public QStyledItemDelegate
{
public:
    using QStyledItemDelegate::QStyledItemDelegate;

protected:
    void initStyleOption(QStyleOptionViewItem *option, const QModelIndex &index) const override
    {
        QStyledItemDelegate::initStyleOption(option, index);
        if (option->state.testFlag(QStyle::State_Selected)) {
            option->state.setFlag(QStyle::State_Selected, false);
            option->font.setBold(true);
        }
    }
};

constexpr int ColumnCheck = 0;
constexpr int ColumnColor = 1;
constexpr int ColumnName = 2;
constexpr int ColumnTo = 3;
constexpr int ColumnFrom = 4;
constexpr int ColumnFirstParameterDescription = 5;
constexpr int ColumnFirstParameterValue = 6;

} // namespace

MainWindow::MainWindow(QWidget *parent)
    : QMainWindow(parent)
    , ui(new Ui::MainWindow)
    , m_server(new Server(this))
    , m_cascade(new NetworkCascade(this))
    , m_network_files_model(new NetworkItemModel(this))
    , m_network_lumped_model(new NetworkItemModel(this))
    , m_network_cascade_model(new NetworkItemModel(this))
    , m_lumpedParameterCount(0)
    , m_lastSelectionOrigin(SelectionOrigin::None)
    , m_networkFrequencyMin(0.0)
    , m_networkFrequencyMax(0.0)
    , m_networkFrequencyPoints(0)
    , m_initialFrequencyConfigured(false)
    , m_mouseWheelMultiplier(1.1)
    , m_cascadeStatusIconContainer(nullptr)
    , m_cascadeStatusIconLayout(nullptr)
{
    ui->setupUi(this);
    setAcceptDrops(true);
    if (QMenuBar* bar = menuBar())
        bar->setVisible(false);
    ui->statusbar->setEnabled(true);
    ui->statusbar->setContentsMargins(0, 0, 0, 0);
    ui->statusbar->setStyleSheet(QStringLiteral("QStatusBar::item { border: none; margin: 0px; padding: 0px; }"));

    if (QLayout* statusLayout = ui->statusbar->layout()) {
        statusLayout->setContentsMargins(0, 0, 0, 0);
        statusLayout->setSpacing(0);
    }

    m_cascadeStatusIconContainer = new QWidget(ui->statusbar);
    m_cascadeStatusIconContainer->setContentsMargins(0, 0, 0, 0);
    m_cascadeStatusIconContainer->setSizePolicy(QSizePolicy::Fixed, QSizePolicy::Fixed);
    m_cascadeStatusIconContainer->setStyleSheet(QStringLiteral("border: none; margin: 0px; padding: 0px;"));
    m_cascadeStatusIconLayout = new QHBoxLayout(m_cascadeStatusIconContainer);
    m_cascadeStatusIconLayout->setContentsMargins(0, 0, 0, 0);
    m_cascadeStatusIconLayout->setSpacing(0);
    ui->statusbar->addWidget(m_cascadeStatusIconContainer, 0);

    ui->splitter_3->setStretchFactor(0, 0);
    ui->splitter_3->setStretchFactor(1, 1);
    ui->splitter_2->setStretchFactor(0, 0);
    ui->splitter_2->setStretchFactor(1, 1);
    ui->checkBoxCrossHair->setChecked(false);
    m_plot_manager = new PlotManager(ui->widgetGraph, this);
    ui->pushButtonSettings->setStyleSheet(ui->pushButtonAutoscale->styleSheet());
    connect(ui->pushButtonSettings, &QPushButton::clicked,
            m_plot_manager, &PlotManager::showPlotSettingsDialog);
    m_cascade->setColor(Qt::magenta);
    connect(ui->checkBoxGateMarkers, &QCheckBox::toggled,
            m_plot_manager, &PlotManager::setGateMarkersVisible);
    connect(m_plot_manager, &PlotManager::gateChanged, this, [this] {
        refreshGateControls();
        updatePlots();
    });

    ui->comboBoxTdrWindow->setSizeAdjustPolicy(QComboBox::AdjustToContents);
    ui->comboBoxTdrWindow->setSizePolicy(QSizePolicy::Fixed, QSizePolicy::Fixed);
    const auto setFieldWidth = [](QLineEdit *edit, int characters) {
        const int padding = edit->sizeHint().width()
                - edit->fontMetrics().horizontalAdvance(QString(17, QLatin1Char('x')));
        edit->setFixedWidth(edit->fontMetrics().horizontalAdvance(
                                QString(characters, QLatin1Char('0'))) + padding);
    };
    setFieldWidth(ui->lineEditGateStart, 6);
    setFieldWidth(ui->lineEditGateStop, 6);
    setFieldWidth(ui->lineEditEpsilonR, 5);
    ui->lineEditGateStart->installEventFilter(this);
    ui->lineEditGateStop->installEventFilter(this);
    ui->lineEditFminNetworks->installEventFilter(this);
    ui->lineEditFmaxNetworks->installEventFilter(this);
    ui->lineEditNpointsNetworks->installEventFilter(this);
    ui->lineEditMouseWheelMult->installEventFilter(this);

    ui->lineEditMouseWheelMult->setText(QString::number(m_mouseWheelMultiplier, 'g', 6));

    Network::TimeGateSettings gateSettings;
    gateSettings.enabled = false;
    gateSettings.startDistance = 0.0;
    gateSettings.stopDistance = 1.0;
    gateSettings.epsilonR = 2.9;
    Network::setTimeGateSettings(gateSettings);
    refreshGateControls();
    ui->checkBoxGate->setChecked(gateSettings.enabled);

    connect(ui->comboBoxTdrWindow, &QComboBox::currentIndexChanged, this, [this] {
        const bool changed = applyGateSettingsFromUi();
        if (changed) updatePlots();
    });
    setupModels();
    setupViews();
    setupShortcuts();

    auto connectGeometryUpdates = [this](QAbstractItemModel *model) {
        if (!model)
            return;
        connect(model, &QAbstractItemModel::modelReset, this, &MainWindow::updateNetworkTablesGeometry);
        connect(model, &QAbstractItemModel::layoutChanged, this, &MainWindow::updateNetworkTablesGeometry);
        connect(model, &QAbstractItemModel::rowsInserted, this, &MainWindow::updateNetworkTablesGeometry);
        connect(model, &QAbstractItemModel::rowsRemoved, this, &MainWindow::updateNetworkTablesGeometry);
        connect(model, &QAbstractItemModel::dataChanged, this, &MainWindow::updateNetworkTablesGeometry);
    };

    connectGeometryUpdates(m_network_files_model);
    connectGeometryUpdates(m_network_lumped_model);

    populateLumpedNetworkTable();
    applyPhaseUnwrapSetting(ui->checkBoxPhaseUnwrap->isChecked());
    updateNetworkFrequencySettings(m_cascade->fmin(), m_cascade->fmax(), m_cascade->pointCount(), false);
    refreshNetworkFrequencyControls();
    ui->tableViewNetworkLumped->viewport()->installEventFilter(this);
    ui->tableViewCascade->viewport()->installEventFilter(this);

    m_plot_manager->setNetworks(m_networks);
    m_plot_manager->setCascade(m_cascade);

    connect(ui->widgetGraph, &QCustomPlot::selectionChangedByUser,
            this, &MainWindow::onGraphSelectionChangedByUser);
    connect(ui->tableViewNetworkFiles->selectionModel(), &QItemSelectionModel::selectionChanged,
            this, &MainWindow::onNetworkFilesSelectionChanged);
    connect(ui->tableViewNetworkLumped->selectionModel(), &QItemSelectionModel::selectionChanged,
            this, &MainWindow::onNetworkLumpedSelectionChanged);
    connect(ui->tableViewCascade->selectionModel(), &QItemSelectionModel::selectionChanged,
            this, &MainWindow::onNetworkCascadeSelectionChanged);
    connect(ui->tableViewNetworkFiles, &QTableView::clicked, this, &MainWindow::onColorColumnClicked);
    connect(ui->tableViewNetworkLumped, &QTableView::clicked, this, &MainWindow::onColorColumnClicked);
    connect(ui->tableViewCascade, &QTableView::clicked, this, &MainWindow::onColorColumnClicked);

    connect(m_server, &Server::filesReceived, this, &MainWindow::onFilesReceived);

    connect(ui->checkBoxCursorA, &QCheckBox::toggled,
            m_plot_manager, &PlotManager::setCursorAVisible);
    connect(ui->checkBoxCursorB, &QCheckBox::toggled,
            m_plot_manager, &PlotManager::setCursorBVisible);
    connect(ui->checkBoxCrossHair, &QCheckBox::toggled,
            m_plot_manager, &PlotManager::setCrosshairEnabled);

    ui->checkBoxS21->setChecked(true);
    updatePlots();
    m_plot_manager->autoscale();
    QTimer::singleShot(0, this, &MainWindow::updateNetworkTablesGeometry);
    updateCascadeStatusIcons();

    for (auto *child : findChildren<QWidget *>()) {
        if (child->acceptDrops())
            child->installEventFilter(this);
    }
}

MainWindow::~MainWindow()
{
    delete ui;
    qDeleteAll(m_networks);
}

namespace {
constexpr int DifferenceRole = Qt::UserRole + 1;
constexpr int PartialVisibilityRole = Qt::UserRole + 2;
constexpr int FileColumn = 2;
constexpr int FolderColumn = 3;
}

void MainWindow::setupShortcuts()
{
    auto *toolbar = ui->fileToolBar;
    auto *open = toolbar->addAction(tr("Open"), this, &MainWindow::on_actionOpen_triggered);
    open->setToolTip(tr("Open Touchstone files (%1)").arg(QKeySequence(QKeySequence::Open).toString(QKeySequence::NativeText)));
    auto *save = toolbar->addAction(tr("Save"), this, &MainWindow::onSaveCascadeTriggered);
    save->setToolTip(tr("Save the cascaded Touchstone result (%1)").arg(QKeySequence(QKeySequence::Save).toString(QKeySequence::NativeText)));
    auto *differenceShortcut = new QShortcut(QKeySequence(Qt::Key_Minus), ui->tableViewNetworkFiles);
    differenceShortcut->setContext(Qt::WidgetWithChildrenShortcut);
    connect(differenceShortcut, &QShortcut::activated, this, &MainWindow::createFileDifferences);

    auto *escape = new QShortcut(QKeySequence(Qt::Key_Escape), this);
    connect(escape, &QShortcut::activated, this, &MainWindow::clearTraceSelection);

    auto *openShortcut = new QShortcut(QKeySequence::Open, this);
    connect(openShortcut, &QShortcut::activated, this, &MainWindow::on_actionOpen_triggered);

    auto *saveShortcut = new QShortcut(QKeySequence::Save, this);
    connect(saveShortcut, &QShortcut::activated, this, &MainWindow::onSaveCascadeTriggered);
}

void MainWindow::setupModels()
{
    m_network_files_model->setColumnCount(7);
    m_network_files_model->setHorizontalHeaderLabels({"  ", "  ", tr("File"), tr("Folder"), "fmin", "fmax", "pts"});
    connect(m_network_files_model, &QStandardItemModel::itemChanged, this, &MainWindow::onNetworkFilesModelChanged);

    m_network_lumped_model->setColumnCount(3);
    m_network_lumped_model->setHorizontalHeaderLabels({"  ", "  ", "Name"});
    connect(m_network_lumped_model, &QStandardItemModel::itemChanged, this, &MainWindow::onNetworkLumpedModelChanged);

    m_network_cascade_model->setColumnCount(3);
    m_network_cascade_model->setHorizontalHeaderLabels({"  ", "  ", "Name"});
    connect(m_network_cascade_model, &QStandardItemModel::itemChanged, this, &MainWindow::onNetworkCascadeModelChanged);
    connect(m_network_cascade_model, &NetworkItemModel::networkDropped, this, &MainWindow::onNetworkDropped);
}

void MainWindow::setupViews()
{
    ui->tableViewNetworkFiles->setModel(m_network_files_model);
    ui->tableViewNetworkFiles->setDragDropMode(QAbstractItemView::DragOnly);
    ui->tableViewNetworkFiles->setSelectionMode(QAbstractItemView::ExtendedSelection);
    ui->tableViewNetworkFiles->setSelectionBehavior(QAbstractItemView::SelectRows);
    ui->tableViewNetworkFiles->setEditTriggers(QAbstractItemView::NoEditTriggers);
    ui->tableViewNetworkFiles->setItemDelegate(new SelectionBoldDelegate(ui->tableViewNetworkFiles));
    ui->tableViewNetworkFiles->setSizePolicy(QSizePolicy::Preferred, QSizePolicy::Maximum);
    auto *files = ui->tableViewNetworkFiles;
    auto *header = files->horizontalHeader();
    header->setSectionsClickable(true);
    header->setSortIndicatorShown(false);
    connect(header, &QHeaderView::sectionClicked, this, [this, header](int column) {
        if (column != FileColumn && column != FolderColumn) {
            header->setSortIndicator(m_fileSortColumn, m_fileSortOrder);
            return;
        }

        const bool reverse = m_fileSortColumn == column && m_fileSortOrder == Qt::AscendingOrder;
        m_fileSortColumn = column;
        m_fileSortOrder = reverse ? Qt::DescendingOrder : Qt::AscendingOrder;
        header->setSortIndicator(m_fileSortColumn, m_fileSortOrder);
        header->setSortIndicatorShown(true);
        sortFileRows();
    });
    setupVisibilityCheckbox(files, m_network_files_model, QStringLiteral("fileVisibilityCheckbox"),
                            tr("Show or hide all file traces"));
    setupTableColumns(files);
    files->viewport()->installEventFilter(this);
    ui->widgetGraph->installEventFilter(this);
    files->setContextMenuPolicy(Qt::CustomContextMenu);
    connect(files, &QWidget::customContextMenuRequested, this, [this, files](const QPoint &pos) {
        updateFileSelectionOrder();
        QMenu menu(files);
        auto *difference = menu.addAction(tr("Create Difference"), this, &MainWindow::createFileDifferences);
        difference->setEnabled(m_fileSelectionOrder.size() == 2 &&
            std::all_of(m_fileSelectionOrder.cbegin(), m_fileSelectionOrder.cend(), [](const auto &index) {
                return index.data(Qt::UserRole).template value<quintptr>() != 0;
            }));
        menu.exec(files->viewport()->mapToGlobal(pos));
    });

    ui->tableViewNetworkLumped->setModel(m_network_lumped_model);
    ui->tableViewNetworkLumped->setDragDropMode(QAbstractItemView::DragOnly);
    ui->tableViewNetworkLumped->setSelectionMode(QAbstractItemView::ExtendedSelection);
    ui->tableViewNetworkLumped->setSelectionBehavior(QAbstractItemView::SelectRows);
    ui->tableViewNetworkLumped->setItemDelegate(new SelectionBoldDelegate(ui->tableViewNetworkLumped));
    ui->tableViewNetworkLumped->setSizePolicy(QSizePolicy::Preferred, QSizePolicy::Maximum);
    setupVisibilityCheckbox(ui->tableViewNetworkLumped, m_network_lumped_model,
                            QStringLiteral("lumpedVisibilityCheckbox"),
                            tr("Show or hide all lumped element traces"));
    setupTableColumns(ui->tableViewNetworkLumped);


    ui->tableViewCascade->setModel(m_network_cascade_model);
    ui->tableViewCascade->setDragEnabled(true);
    ui->tableViewCascade->setAcceptDrops(true);
    ui->tableViewCascade->setDragDropMode(QAbstractItemView::DragDrop);
    ui->tableViewCascade->setDefaultDropAction(Qt::MoveAction);
    ui->tableViewCascade->setSelectionMode(QAbstractItemView::ExtendedSelection);
    ui->tableViewCascade->setSelectionBehavior(QAbstractItemView::SelectRows);
    ui->tableViewCascade->setDropIndicatorShown(true);
    ui->tableViewCascade->setItemDelegate(new SelectionBoldDelegate(ui->tableViewCascade));
    setupVisibilityCheckbox(ui->tableViewCascade, m_network_cascade_model,
                            QStringLiteral("cascadeVisibilityCheckbox"),
                            tr("Show or hide the cascade trace"));
    setupTableColumns(ui->tableViewCascade);
}

void MainWindow::setupVisibilityCheckbox(QTableView *view, NetworkItemModel *model,
                                         const QString &objectName, const QString &label)
{
    auto *header = view->horizontalHeader();
    auto *box = new QCheckBox(header->viewport());
    box->setObjectName(objectName);
    box->setAccessibleName(label);
    box->setToolTip(label);
    box->setTristate(true);

    const auto positionCheckbox = [header, box] {
        box->resize(box->sizeHint());
        box->move(header->sectionViewportPosition(ColumnCheck) +
                      (header->sectionSize(ColumnCheck) - box->width()) / 2,
                  (header->height() - box->height()) / 2);
    };
    connect(header, &QHeaderView::geometriesChanged, box, positionCheckbox);
    connect(header, &QHeaderView::sectionResized, box, positionCheckbox);
    connect(view->horizontalScrollBar(), &QScrollBar::valueChanged, box, positionCheckbox);
    positionCheckbox();

    const auto updateCheckbox = [model, box] {
        int checked = 0;
        const int count = model->rowCount();
        for (int row = 0; row < count; ++row)
            checked += model->item(row, ColumnCheck)->checkState() == Qt::Checked;
        box->setEnabled(count > 0);
        box->setCheckState(checked == 0 ? Qt::Unchecked
            : checked == count ? Qt::Checked : Qt::PartiallyChecked);
        if (box->checkState() == Qt::PartiallyChecked) {
            // Keep the remembered state with each item so it follows sorted and moved rows.
            const QSignalBlocker blocker(model);
            for (int row = 0; row < count; ++row) {
                auto *item = model->item(row, ColumnCheck);
                item->setData(item->checkState() == Qt::Checked, PartialVisibilityRole);
            }
        }
    };
    connect(model, &QAbstractItemModel::rowsInserted, box, updateCheckbox);
    connect(model, &QAbstractItemModel::rowsRemoved, box, updateCheckbox);
    connect(model, &QAbstractItemModel::dataChanged, box,
            [this, updateCheckbox](const QModelIndex &first, const QModelIndex &, const QList<int> &roles) {
        if (!m_changingTraceVisibility && first.column() == ColumnCheck &&
                (roles.isEmpty() || roles.contains(Qt::CheckStateRole)))
            updateCheckbox();
    });
    connect(box, &QCheckBox::clicked, this, [this, model, box, updateCheckbox] {
        // Qt cycles unchecked -> partial -> checked -> unchecked.
        const auto state = box->checkState();
        const int count = model->rowCount();
        bool restorePartial = false;
        if (state == Qt::PartiallyChecked) {
            for (int row = 0; row < count && !restorePartial; ++row)
                restorePartial = model->item(row, ColumnCheck)->data(PartialVisibilityRole).toBool();
        }
        {
            QScopedValueRollback bulkChange(m_changingTraceVisibility, true);
            for (int row = 0; row < count; ++row) {
                auto *item = model->item(row, ColumnCheck);
                const bool visible = state != Qt::Unchecked &&
                    (!restorePartial || item->data(PartialVisibilityRole).toBool());
                item->setCheckState(visible ? Qt::Checked : Qt::Unchecked);
            }
        }
        updateCheckbox();
        updatePlots();
        if (model == m_network_cascade_model)
            updateCascadeStatusIcons();
    });
    updateCheckbox();
}

void MainWindow::setupTableColumns(QTableView* view)
{
    view->resizeColumnToContents(0);
    view->resizeColumnToContents(1);
    QHeaderView *header = view->horizontalHeader();
    if (auto *box = header->viewport()->findChild<QCheckBox *>())
        view->setColumnWidth(ColumnCheck, qMax(view->columnWidth(ColumnCheck), box->sizeHint().width() + 4));
    header->setSectionResizeMode(0, QHeaderView::Fixed);
    header->setSectionResizeMode(1, QHeaderView::Fixed);
    for (int i = 2; i < view->model()->columnCount(); ++i) {
        header->setSectionResizeMode(i, QHeaderView::ResizeToContents);
    }

    if (view != ui->tableViewNetworkLumped && view != ui->tableViewCascade)
        return;

    QFont valueFont = view->font();
    valueFont.setBold(true);
    const int margin = view->style()->pixelMetric(QStyle::PM_FocusFrameHMargin, nullptr, view) + 1;
    const int valueWidth = QFontMetrics(valueFont).horizontalAdvance(QString(9, QLatin1Char('0')))
            + 2 * margin + (view->showGrid() ? 1 : 0);
    for (int column = ColumnFirstParameterValue; column < view->model()->columnCount(); column += 2) {
        header->setSectionResizeMode(column, QHeaderView::Fixed);
        view->setColumnWidth(column, valueWidth);
    }
}

void MainWindow::resizeEvent(QResizeEvent *event)
{
    QMainWindow::resizeEvent(event);
    updateNetworkTablesGeometry();
}

void MainWindow::updateNetworkTablesGeometry()
{
    int filesHeight = adjustTableViewToContents(ui->tableViewNetworkFiles);
    int lumpedHeight = adjustTableViewToContents(ui->tableViewNetworkLumped);

    if (filesHeight > 0) {
        ui->splitter_3->setSizes(QList<int>{filesHeight, 1});
    }

    if (lumpedHeight > 0) {
        ui->splitter_2->setSizes(QList<int>{lumpedHeight, 1});
    }
}

int MainWindow::adjustTableViewToContents(QTableView *view)
{
    if (!view || !view->model())
        return 0;

    view->setMaximumHeight(QWIDGETSIZE_MAX);
    view->resizeRowsToContents();

    QHeaderView *header = view->horizontalHeader();
    int headerHeight = header && header->isVisible() ? header->height() : 0;
    if (header && headerHeight == 0) {
        headerHeight = header->sizeHint().height();
    }

    int height = headerHeight;
    const int rows = view->model()->rowCount();
    for (int row = 0; row < rows; ++row) {
        height += view->rowHeight(row);
    }

    height += 2 * view->frameWidth();

    if (QScrollBar *scrollBar = view->horizontalScrollBar()) {
        if (scrollBar->isVisible()) {
            height += scrollBar->height();
        }
    }

    if (height <= 0) {
        height = view->sizeHint().height();
    }

    if (height <= 0) {
        height = headerHeight;
    }

    if (height <= 0) {
        height = 1;
    }

    view->setMaximumHeight(height);
    view->setMinimumHeight(0);
    view->updateGeometry();
    return height;
}

void MainWindow::configureLumpedAndCascadeColumns(int parameterCount)
{
    m_lumpedParameterCount = parameterCount;

    QStringList headers = {"  ", "  ", "Name", "To", "From"};
    for (int i = 0; i < parameterCount; ++i) {
        headers << QStringLiteral("Par%1").arg(i + 1);
        headers << QStringLiteral("Val%1").arg(i + 1);
    }

    m_network_lumped_model->setColumnCount(headers.size());
    m_network_lumped_model->setHorizontalHeaderLabels(headers);
    ui->tableViewNetworkLumped->hideColumn(ColumnTo);
    ui->tableViewNetworkLumped->hideColumn(ColumnFrom);

    m_network_cascade_model->setColumnCount(headers.size());
    m_network_cascade_model->setHorizontalHeaderLabels(headers);

    updateNetworkTablesGeometry();
}

void MainWindow::appendPortItems(QList<QStandardItem*>& row, int toPort, int fromPort, bool editable)
{
    auto makePortItem = [&](int port) {
        QStandardItem* item = new QStandardItem(port > 0 ? QString::number(port) : QString());
        Qt::ItemFlags flags = Qt::ItemIsSelectable | Qt::ItemIsEnabled;
        if (editable)
            flags |= Qt::ItemIsEditable;
        item->setFlags(flags);
        item->setTextAlignment(Qt::AlignCenter);
        return item;
    };

    row.append(makePortItem(toPort));
    row.append(makePortItem(fromPort));
}

void MainWindow::appendParameterItems(QList<QStandardItem*>& row, Network* network)
{
    auto lumped = dynamic_cast<NetworkLumped*>(network);
    for (int paramIndex = 0; paramIndex < m_lumpedParameterCount; ++paramIndex) {
        QStandardItem* descriptionItem = new QStandardItem();
        descriptionItem->setFlags(Qt::ItemIsEnabled | Qt::ItemIsSelectable);

        QStandardItem* valueItem = new QStandardItem();
        if (lumped && paramIndex < lumped->parameterCount()) {
            descriptionItem->setText(lumped->parameterDescription(paramIndex));
            valueItem->setText(Network::formatEngineering(lumped->parameterValue(paramIndex), false));
            valueItem->setTextAlignment(Qt::AlignRight | Qt::AlignVCenter);
            valueItem->setFlags(Qt::ItemIsSelectable | Qt::ItemIsEditable | Qt::ItemIsEnabled);
        } else {
            valueItem->setFlags(Qt::ItemIsEnabled | Qt::ItemIsSelectable);
        }

        row.append(descriptionItem);
        row.append(valueItem);
    }
}

bool MainWindow::isParameterValueColumn(int column) const
{
    if (m_lumpedParameterCount <= 0)
        return false;

    if (column < ColumnFirstParameterValue)
        return false;

    int maxColumn = ColumnFirstParameterValue + 2 * m_lumpedParameterCount - 2;
    if (column > maxColumn)
        return false;

    return (column - ColumnFirstParameterValue) % 2 == 0;
}

int MainWindow::parameterIndexFromColumn(int column) const
{
    if (!isParameterValueColumn(column))
        return -1;
    return (column - ColumnFirstParameterValue) / 2;
}

void MainWindow::populateLumpedNetworkTable()
{
    m_networks.append(new NetworkLumped(NetworkLumped::NetworkType::R_series, {50.0}));
    m_networks.append(new NetworkLumped(NetworkLumped::NetworkType::R_shunt, {50.0}));
    m_networks.append(new NetworkLumped(NetworkLumped::NetworkType::C_series, {1.0}));
    m_networks.append(new NetworkLumped(NetworkLumped::NetworkType::C_shunt, {1.0}));
    m_networks.append(new NetworkLumped(NetworkLumped::NetworkType::L_series, {1.0, 1.0}));
    m_networks.append(new NetworkLumped(NetworkLumped::NetworkType::L_shunt, {1.0, 1.0}));
    m_networks.append(new NetworkLumped(NetworkLumped::NetworkType::TransmissionLine, {1.0, 50.0, 1.0}));
    m_networks.append(new NetworkLumped(NetworkLumped::NetworkType::TransmissionLineLossy, {1.0, 50.0, 1.0, 10.0, 1.0, 1e9}));
    m_networks.append(new NetworkLumped(NetworkLumped::NetworkType::RLC_series_shunt));
    m_networks.append(new NetworkLumped(NetworkLumped::NetworkType::RLC_parallel_series));

    m_lumpedParameterCount = 0;
    for (auto network_ptr : std::as_const(m_networks)) {
        if (auto lumped = dynamic_cast<NetworkLumped*>(network_ptr)) {
            m_lumpedParameterCount = std::max(m_lumpedParameterCount, lumped->parameterCount());
        }
    }

    configureLumpedAndCascadeColumns(m_lumpedParameterCount);

    m_network_lumped_model->removeRows(0, m_network_lumped_model->rowCount());

    for (auto network_ptr : std::as_const(m_networks)) {
        if (dynamic_cast<NetworkLumped*>(network_ptr)) {
            network_ptr->setColor(m_plot_manager->nextColor());
            QList<QStandardItem*> row;
            QStandardItem* checkItem = new QStandardItem();
            checkItem->setCheckable(true);
            checkItem->setCheckState(Qt::Unchecked);
            checkItem->setData(QVariant::fromValue(reinterpret_cast<quintptr>(network_ptr)), Qt::UserRole);
            row.append(checkItem);
            QStandardItem* colorItem = new QStandardItem();
            colorItem->setFlags(Qt::ItemIsEnabled | Qt::ItemIsSelectable);
            colorItem->setBackground(network_ptr->color());
            row.append(colorItem);
        QStandardItem* nameItem = new QStandardItem(network_ptr->displayName());
        nameItem->setFlags(Qt::ItemIsEnabled | Qt::ItemIsSelectable);
        row.append(nameItem);
        const int portCount = std::max(network_ptr->portCount(), 1);
        const int defaultFrom = 1;
        const int defaultTo = (portCount >= 2) ? 2 : defaultFrom;
        appendPortItems(row, defaultTo, defaultFrom, false);
        appendParameterItems(row, network_ptr);
        m_network_lumped_model->appendRow(row);
    }
    }

    setupTableColumns(ui->tableViewNetworkLumped);
    setupTableColumns(ui->tableViewCascade);
    applyPhaseUnwrapSetting(ui->checkBoxPhaseUnwrap->isChecked());
}

void MainWindow::processFiles(const QStringList &files, bool autoscale)
{
    for (const QString &file : files) {
        auto *network = new NetworkFile(file);
        network->setColor(m_plot_manager->nextColor());
        QList<QStandardItem*> row;
        QStandardItem* checkItem = new QStandardItem();
        checkItem->setCheckable(true);
        checkItem->setCheckState(Qt::Checked);
        checkItem->setData(QVariant::fromValue(reinterpret_cast<quintptr>(network)), Qt::UserRole);
        row.append(checkItem);

        QStandardItem* colorItem = new QStandardItem();
        colorItem->setFlags(Qt::ItemIsEnabled | Qt::ItemIsSelectable);
        colorItem->setBackground(network->color());
        row.append(colorItem);

        QStandardItem* nameItem = new QStandardItem(network->name());
        nameItem->setToolTip(network->filePath());
        nameItem->setFlags(Qt::ItemIsEnabled | Qt::ItemIsSelectable);
        row.append(nameItem);

        auto makeInfoItem = [](const QString& text) {
            QStandardItem* item = new QStandardItem(text);
            item->setFlags(Qt::ItemIsEnabled | Qt::ItemIsSelectable);
            return item;
        };

        const QFileInfo info(network->filePath());
        auto *folderItem = makeInfoItem(info.absoluteDir().dirName());
        folderItem->setToolTip(info.absoluteFilePath());
        row.append(folderItem);
        row.append(makeInfoItem(Network::formatEngineering(network->fmin())));
        row.append(makeInfoItem(Network::formatEngineering(network->fmax())));
        row.append(makeInfoItem(QString::number(network->frequencies().size())));

        m_network_files_model->appendRow(row);
        m_networks.append(network);
    }
    sortFileRows();
    applyPhaseUnwrapSetting(ui->checkBoxPhaseUnwrap->isChecked());
    m_plot_manager->setNetworks(m_networks);
    updatePlots();
    if(autoscale) m_plot_manager->autoscale();
}

void MainWindow::clearCascade()
{
    m_cascade->clearNetworks();
    m_network_cascade_model->removeRows(0, m_network_cascade_model->rowCount());
    updatePlots();
    updateCascadeStatusIcons();
}

void MainWindow::addNetworkToCascade(Network* network)
{
    if (!network)
        return;

    if (network->parent() != m_cascade) {
        network->setParent(m_cascade);
    }

    if (network->color() == QColor(Qt::black)) {
        network->setColor(m_plot_manager->nextColor());
    }

    m_cascade->addNetwork(network);
    const int insertedIndex = m_cascade->getNetworks().size() - 1;
    const auto portSelection = m_cascade->networkPortSelection(insertedIndex);

    QList<QStandardItem*> items;
    QStandardItem* checkItem = new QStandardItem();
    checkItem->setCheckable(true);
    checkItem->setCheckState(network->isActive() ? Qt::Checked : Qt::Unchecked);
    checkItem->setData(QVariant::fromValue(reinterpret_cast<quintptr>(network)), Qt::UserRole);
    items.append(checkItem);

    QStandardItem* colorItem = new QStandardItem();
    colorItem->setFlags(Qt::ItemIsEnabled | Qt::ItemIsSelectable);
    colorItem->setBackground(m_cascade->color());
    items.append(colorItem);

    QStandardItem* nameItem = new QStandardItem(network->displayName());
    nameItem->setFlags(Qt::ItemIsEnabled | Qt::ItemIsSelectable);
    items.append(nameItem);

    appendPortItems(items, portSelection.first, portSelection.second, true);
    appendParameterItems(items, network);
    m_network_cascade_model->appendRow(items);
    updateCascadeColorColumn();

    applyPhaseUnwrapSetting(ui->checkBoxPhaseUnwrap->isChecked());
    updatePlots();
    updateCascadeStatusIcons();
}

void MainWindow::updateCascadeColorColumn()
{
    if (!m_network_cascade_model)
        return;

    if (!m_cascade)
        return;

    const QColor cascadeColor = m_cascade->color();
    for (int r = 0; r < m_network_cascade_model->rowCount(); ++r) {
        if (QStandardItem* colorItem = m_network_cascade_model->item(r, ColumnColor))
            colorItem->setBackground(cascadeColor);
    }
}

Eigen::VectorXd MainWindow::cascadeFrequencyVector() const
{
    if (!m_cascade)
        return {};

    int points = m_networkFrequencyPoints > 1 ? m_networkFrequencyPoints : m_cascade->pointCount();
    if (points < 2)
        points = std::max(2, m_cascade->pointCount());
    if (points < 2)
        points = 2;

    double fmin = (m_networkFrequencyMin > 0.0) ? m_networkFrequencyMin : m_cascade->fmin();
    double fmax = (m_networkFrequencyMax > 0.0) ? m_networkFrequencyMax : m_cascade->fmax();

    if (fmax <= fmin) {
        const double cascadeFmin = m_cascade->fmin();
        const double cascadeFmax = m_cascade->fmax();
        if (cascadeFmax > cascadeFmin) {
            fmin = cascadeFmin;
            fmax = cascadeFmax;
        } else {
            fmin = 1e6;
            fmax = 10e9;
        }
    }

    return Eigen::VectorXd::LinSpaced(points, fmin, fmax);
}

void MainWindow::setCascadeFrequencyRange(double fmin, double fmax)
{
    if (fmax <= fmin)
        return;
    int points = m_networkFrequencyPoints > 1 ? m_networkFrequencyPoints : m_cascade->pointCount();
    if (points < 2)
        points = 2;
    updateNetworkFrequencySettings(fmin, fmax, points);
    refreshNetworkFrequencyControls();
    updatePlots();
}

void MainWindow::setCascadePointCount(int pointCount)
{
    if (pointCount < 2)
        pointCount = 2;
    double fmin = (m_networkFrequencyMin > 0.0) ? m_networkFrequencyMin : m_cascade->fmin();
    double fmax = (m_networkFrequencyMax > 0.0) ? m_networkFrequencyMax : m_cascade->fmax();
    if (fmax <= fmin) {
        fmin = m_cascade->fmin();
        fmax = m_cascade->fmax();
    }
    updateNetworkFrequencySettings(fmin, fmax, pointCount);
    refreshNetworkFrequencyControls();
    updatePlots();
}

void MainWindow::initializeFrequencyControls(bool freqSpecified, double fmin, double fmax, int pointCount, bool hasInitialFiles)
{
    if (m_initialFrequencyConfigured)
        return;

    if (freqSpecified && fmax > fmin) {
        if (pointCount < 2)
            pointCount = 2;
        updateNetworkFrequencySettings(fmin, fmax, pointCount, true);
    } else if (freqSpecified) {
        updateNetworkFrequencySettings(m_cascade->fmin(), m_cascade->fmax(), m_cascade->pointCount(), true);
    } else if (hasInitialFiles) {
        double detectedMin = std::numeric_limits<double>::max();
        double detectedMax = std::numeric_limits<double>::lowest();
        int detectedPoints = 0;
        bool anyFrequencies = false;

        for (Network* network : std::as_const(m_networks)) {
            if (!network)
                continue;

            if (!dynamic_cast<NetworkFile*>(network))
                continue;

            const QVector<double> freqs = network->frequencies();
            if (freqs.isEmpty())
                continue;

            anyFrequencies = true;
            detectedMin = std::min(detectedMin, network->fmin());
            detectedMax = std::max(detectedMax, network->fmax());
            detectedPoints = std::max(detectedPoints, static_cast<int>(freqs.size()));
        }

        if (anyFrequencies && detectedMax > detectedMin) {
            if (detectedPoints < 2)
                detectedPoints = 2;
            updateNetworkFrequencySettings(detectedMin, detectedMax, detectedPoints, true);
        } else {
            updateNetworkFrequencySettings(m_cascade->fmin(), m_cascade->fmax(), m_cascade->pointCount(), true);
        }
    } else {
        updateNetworkFrequencySettings(m_cascade->fmin(), m_cascade->fmax(), m_cascade->pointCount(), true);
    }

    refreshNetworkFrequencyControls();
    m_initialFrequencyConfigured = true;
}

NetworkCascade* MainWindow::cascade() const
{
    return m_cascade;
}

QTableView* MainWindow::cascadeTableView() const
{
    return ui ? ui->tableViewCascade : nullptr;
}

void MainWindow::onFilesReceived(const QStringList &files)
{
    processFiles(files);
}

void MainWindow::onNetworkDropped(Network* network, int row, const QModelIndex& parent)
{
    Q_UNUSED(parent);

    if (row < 0 || row > m_network_cascade_model->rowCount())
        row = m_network_cascade_model->rowCount();

    const QList<Network*> cascadeNets = m_cascade->getNetworks();
    int existingIndex = cascadeNets.indexOf(network);

    if (existingIndex >= 0) {
        if (existingIndex != row) {
            m_cascade->moveNetwork(existingIndex, row);
            auto items = m_network_cascade_model->takeRow(existingIndex);
            m_network_cascade_model->insertRow(row, items);
        }
    } else {
        Network* cloned = network->clone(m_cascade);
        m_cascade->insertNetwork(row, cloned);
        const auto portSelection = m_cascade->networkPortSelection(row);

        QList<QStandardItem*> items;
        QStandardItem* checkItem = new QStandardItem();
        checkItem->setCheckable(true);
        checkItem->setCheckState(cloned->isActive() ? Qt::Checked : Qt::Unchecked);
        checkItem->setData(QVariant::fromValue(reinterpret_cast<quintptr>(cloned)), Qt::UserRole);
        items.append(checkItem);
        QStandardItem* colorItem = new QStandardItem();
        colorItem->setFlags(Qt::ItemIsEnabled | Qt::ItemIsSelectable);
        colorItem->setBackground(m_cascade->color());
        items.append(colorItem);
        QStandardItem* nameItem = new QStandardItem(cloned->displayName());
        nameItem->setFlags(Qt::ItemIsEnabled | Qt::ItemIsSelectable);
        items.append(nameItem);
        appendPortItems(items, portSelection.first, portSelection.second, true);
        appendParameterItems(items, cloned);
        m_network_cascade_model->insertRow(row, items);
    }

    updateCascadeColorColumn();
    updatePlots();
    updateCascadeStatusIcons();
}

void MainWindow::updatePlots()
{
    QStringList checked_sparams;
    if (ui->checkBoxS11->isChecked()) checked_sparams << "s11";
    if (ui->checkBoxS21->isChecked()) checked_sparams << "s21";
    if (ui->checkBoxS31->isChecked()) checked_sparams << "s31";
    if (ui->checkBoxS12->isChecked()) checked_sparams << "s12";
    if (ui->checkBoxS22->isChecked()) checked_sparams << "s22";
    if (ui->checkBoxS32->isChecked()) checked_sparams << "s32";
    if (ui->checkBoxS13->isChecked()) checked_sparams << "s13";
    if (ui->checkBoxS23->isChecked()) checked_sparams << "s23";
    if (ui->checkBoxS33->isChecked()) checked_sparams << "s33";

    PlotType type = PlotType::Magnitude;
    if (ui->checkBoxTDR->isChecked())
        type = PlotType::TDR;
    else if (ui->checkBoxGroupDelay->isChecked())
        type = PlotType::GroupDelay;
    else if (ui->checkBoxPhase->isChecked())
        type = PlotType::Phase;
    else if (ui->checkBoxVSWR->isChecked())
        type = PlotType::VSWR;
    else if (ui->checkBoxSmith->isChecked())
        type = PlotType::Smith;

    m_plot_manager->updatePlots(checked_sparams, type);
    syncDifferenceRows();
}

void MainWindow::applyPhaseUnwrapSetting(bool unwrap)
{
    for (Network* network : std::as_const(m_networks)) {
        if (network)
            network->setUnwrapPhase(unwrap);
    }

    if (m_cascade) {
        m_cascade->setUnwrapPhase(unwrap);
        const QList<Network*>& cascadeNetworks = m_cascade->getNetworks();
        for (Network* network : cascadeNetworks) {
            if (network)
                network->setUnwrapPhase(unwrap);
        }
    }
}

void MainWindow::updateCascadeStatusIcons()
{
    if (!ui || !ui->statusbar)
        return;

    if (!m_cascadeStatusIconContainer || !m_cascadeStatusIconLayout)
        return;

    // Clear existing widgets
    while (QLayoutItem* item = m_cascadeStatusIconLayout->takeAt(0)) {
        if (QWidget* widget = item->widget())
            delete widget;
        delete item;
    }

    m_cascadeStatusIconContainer->setVisible(false);

    if (!m_cascade)
        return;

    QStringList iconKeys;
    const QList<Network*> cascadeNetworks = m_cascade->getNetworks();
    for (Network* network : cascadeNetworks) {
        if (!network || !network->isActive())
            continue;
        const QString iconKey = iconResourceForNetwork(network);
        if (!iconKey.isEmpty())
            iconKeys.append(iconKey);
    }

    if (iconKeys.isEmpty())
        return;

    iconKeys.prepend(QStringLiteral("p1"));
    iconKeys.append(QStringLiteral("p2"));

    // Make sure the layout inside the status bar respects fixed sizes
    m_cascadeStatusIconLayout->setSizeConstraint(QLayout::SetFixedSize);

    for (const QString& key : std::as_const(iconKeys)) {
        QPixmap pixmap(QStringLiteral(":/icons/%1.png").arg(key));
        if (pixmap.isNull())
            continue;

        QLabel* label = new QLabel(m_cascadeStatusIconContainer);
        label->setPixmap(pixmap);

        // 🔑 Critical for pixel accuracy in QStatusBar
        label->setSizePolicy(QSizePolicy::Fixed, QSizePolicy::Fixed);
        label->setFixedSize(pixmap.size());       // match PNG size exactly
        label->setScaledContents(false);          // no scaling
        label->setAlignment(Qt::AlignCenter);

        label->setContentsMargins(0, 0, 0, 0);
        label->setMargin(0);
        label->setStyleSheet("border: none; margin: 0px; padding: 0px;");

        m_cascadeStatusIconLayout->addWidget(label);
    }

    m_cascadeStatusIconContainer->setVisible(m_cascadeStatusIconLayout->count() > 0);
}


QString MainWindow::iconResourceForNetwork(const Network* network) const
{
    if (!network)
        return QString();

    if (qobject_cast<const NetworkFile*>(network))
        return QStringLiteral("fileNetwork");

    if (const auto* lumped = dynamic_cast<const NetworkLumped*>(network)) {
        switch (lumped->type()) {
        case NetworkLumped::NetworkType::R_series:
            return QStringLiteral("R_series");
        case NetworkLumped::NetworkType::R_shunt:
            return QStringLiteral("R_shunt");
        case NetworkLumped::NetworkType::C_series:
            return QStringLiteral("C_series");
        case NetworkLumped::NetworkType::C_shunt:
            return QStringLiteral("C_shunt");
        case NetworkLumped::NetworkType::L_series:
            return QStringLiteral("L_series");
        case NetworkLumped::NetworkType::L_shunt:
            return QStringLiteral("L_shunt");
        case NetworkLumped::NetworkType::TransmissionLine:
            return QStringLiteral("TL");
        case NetworkLumped::NetworkType::TransmissionLineLossy:
            return QStringLiteral("TL_lossy");
        case NetworkLumped::NetworkType::RLC_series_shunt:
            return QStringLiteral("RLC_ser_shunt");
        case NetworkLumped::NetworkType::RLC_parallel_series:
            return QStringLiteral("RLC_par_ser");
        }
    }

    return QString();
}


void MainWindow::onNetworkFilesModelChanged(QStandardItem *item)
{
    if (item->column() != 0)
        return;

    auto *network = reinterpret_cast<Network *>(item->data(Qt::UserRole).value<quintptr>());
    const bool visible = item->checkState() == Qt::Checked;
    if (network)
        network->setVisible(visible);
    const auto differenceId = item->data(DifferenceRole).value<quintptr>();
    if (differenceId) {
        for (int i = 0; i < ui->widgetGraph->graphCount(); ++i) {
            auto *graph = ui->widgetGraph->graph(i);
            if (reinterpret_cast<quintptr>(graph) == differenceId && graph->property("math_plot").toBool()) {
                graph->setProperty("math_plot_enabled", visible);
                if (!visible)
                    graph->setSelection(QCPDataSelection());
                break;
            }
        }
    }
    if (!m_changingTraceVisibility)
        updatePlots();
}

void MainWindow::onNetworkLumpedModelChanged(QStandardItem *item)
{
    if (item->column() == 0) {
        quintptr net_ptr_val = item->data(Qt::UserRole).value<quintptr>();
        Network* network = reinterpret_cast<Network*>(net_ptr_val);
        if(network) {
            network->setVisible(item->checkState() == Qt::Checked);
            if (!m_changingTraceVisibility)
                updatePlots();
        }
    } else if (isParameterValueColumn(item->column())) {
        int parameterIndex = parameterIndexFromColumn(item->column());
        if (parameterIndex < 0)
            return;
        quintptr net_ptr_val = m_network_lumped_model->item(item->row(), 0)->data(Qt::UserRole).value<quintptr>();
        NetworkLumped* network = dynamic_cast<NetworkLumped*>(reinterpret_cast<Network*>(net_ptr_val));
        if(network && parameterIndex < network->parameterCount()) {
            bool ok = false;
            double val = item->text().toDouble(&ok);
            if (ok) {
                network->setParameterValue(parameterIndex, val);
                m_network_lumped_model->item(item->row(), 2)->setText(network->displayName());
                updatePlots();
            }
            {
                QSignalBlocker blocker(m_network_lumped_model);
                item->setText(Network::formatEngineering(network->parameterValue(parameterIndex), false));
            }
        } else {
            QSignalBlocker blocker(m_network_lumped_model);
            item->setText(QString());
        }
    }
}

void MainWindow::onNetworkCascadeModelChanged(QStandardItem *item)
{
    if (item->column() == ColumnCheck) {
        quintptr net_ptr_val = item->data(Qt::UserRole).value<quintptr>();
        Network* network = reinterpret_cast<Network*>(net_ptr_val);
        if(network) {
            network->setActive(item->checkState() == Qt::Checked);
            if (!m_changingTraceVisibility) {
                updatePlots();
                updateCascadeStatusIcons();
            }
        }
    } else if (item->column() == ColumnTo || item->column() == ColumnFrom) {
        if (!m_cascade)
            return;

        const int row = item->row();
        if (row < 0 || row >= m_cascade->getNetworks().size())
            return;

        bool ok = false;
        int value = item->text().toInt(&ok);

        int toPort = m_cascade->toPort(row);
        int fromPort = m_cascade->fromPort(row);

        if (item->column() == ColumnTo && ok)
            toPort = value;
        else if (item->column() == ColumnFrom && ok)
            fromPort = value;

        m_cascade->setNetworkPortSelection(row, toPort, fromPort);
        const auto selection = m_cascade->networkPortSelection(row);

        {
            QSignalBlocker blocker(m_network_cascade_model);
            if (QStandardItem* toItem = m_network_cascade_model->item(row, ColumnTo))
                toItem->setText(QString::number(selection.first));
            if (QStandardItem* fromItem = m_network_cascade_model->item(row, ColumnFrom))
                fromItem->setText(QString::number(selection.second));
        }

        updatePlots();
        updateCascadeStatusIcons();
    } else if (isParameterValueColumn(item->column())) {
        int parameterIndex = parameterIndexFromColumn(item->column());
        if (parameterIndex < 0)
            return;
        quintptr net_ptr_val = m_network_cascade_model->item(item->row(), ColumnCheck)->data(Qt::UserRole).value<quintptr>();
        Network* network_base = reinterpret_cast<Network*>(net_ptr_val);
        if(auto network = dynamic_cast<NetworkLumped*>(network_base)) {
            if (parameterIndex >= network->parameterCount()) {
                QSignalBlocker blocker(m_network_cascade_model);
                item->setText(QString());
                return;
            }
            bool ok = false;
            double val = item->text().toDouble(&ok);
            if (ok) {
                network->setParameterValue(parameterIndex, val);
                m_network_cascade_model->item(item->row(), 2)->setText(network->displayName());
                updatePlots();
            }
            {
                QSignalBlocker blocker(m_network_cascade_model);
                item->setText(Network::formatEngineering(network->parameterValue(parameterIndex), false));
            }
        } else {
            QSignalBlocker blocker(m_network_cascade_model);
            item->setText(QString());
        }
    }
}

void MainWindow::onGraphSelectionChangedByUser()
{
    m_lastSelectionOrigin = SelectionOrigin::Graph;

    QSet<quintptr> selectedDifferences;
    QSet<Network*> selectedNetworks;
    bool cascadeSelected = false;
    const auto plottables = ui->widgetGraph->selectedPlottables();
    for (QCPAbstractPlottable *plottable : plottables) {
        if (!plottable)
            continue;
        if (plottable->property("math_plot").toBool())
            selectedDifferences.insert(reinterpret_cast<quintptr>(plottable));

        quintptr ptrVal = plottable->property("network_ptr").value<quintptr>();
        Network* network = reinterpret_cast<Network*>(ptrVal);
        if (!network)
            continue;
        if (network == m_cascade) {
            cascadeSelected = true;
            continue;
        }
        selectedNetworks.insert(network);
    }

    auto syncSelection = [&](QTableView *view, NetworkItemModel *model) {
        if (!view || !model)
            return;

        if (QItemSelectionModel *selModel = view->selectionModel()) {
            QSignalBlocker blocker(selModel);
            selModel->clearSelection();
            for (int row = 0; row < model->rowCount(); ++row) {
                QStandardItem *item = model->item(row, 0);
                if (!item)
                    continue;
                quintptr ptrVal = item->data(Qt::UserRole).value<quintptr>();
                Network *network = reinterpret_cast<Network*>(ptrVal);
                if (selectedNetworks.contains(network) ||
                    selectedDifferences.contains(item->data(DifferenceRole).value<quintptr>())) {
                    selModel->select(model->index(row, 0), QItemSelectionModel::Select | QItemSelectionModel::Rows);
                }
            }
        }
    };

    syncSelection(ui->tableViewNetworkFiles, m_network_files_model);
    syncSelection(ui->tableViewNetworkLumped, m_network_lumped_model);
    syncSelection(ui->tableViewCascade, m_network_cascade_model);
    updateFileSelectionOrder();

    if (cascadeSelected) {
        if (QItemSelectionModel *selModel = ui->tableViewCascade->selectionModel()) {
            QSignalBlocker blocker(selModel);
            selModel->clearSelection();
            for (int row = 0; row < m_network_cascade_model->rowCount(); ++row) {
                selModel->select(m_network_cascade_model->index(row, 0),
                                 QItemSelectionModel::Select | QItemSelectionModel::Rows);
            }
        }
    }
}

void MainWindow::updateFileSelectionOrder()
{
    const auto rows = ui->tableViewNetworkFiles->selectionModel()->selectedRows();
    m_fileSelectionOrder.removeIf([&rows](const auto &index) {
        return !index.isValid() || !rows.contains(index);
    });
    for (const auto &row : rows) {
        if (!m_fileSelectionOrder.contains(row))
            m_fileSelectionOrder.append(row);
    }
}

void MainWindow::onNetworkFilesSelectionChanged(const QItemSelection &, const QItemSelection &)
{
    updateFileSelectionOrder();
    QWidget *focusWidget = QApplication::focusWidget();
    if ((focusWidget && (focusWidget == ui->tableViewNetworkFiles || ui->tableViewNetworkFiles->isAncestorOf(focusWidget))) ||
        ui->tableViewNetworkFiles->hasFocus() || ui->tableViewNetworkFiles->viewport()->hasFocus()) {
        m_lastSelectionOrigin = SelectionOrigin::Files;
    }
    updateGraphSelectionFromTables();
}

void MainWindow::onNetworkLumpedSelectionChanged(const QItemSelection &selected, const QItemSelection &deselected)
{
    Q_UNUSED(selected);
    Q_UNUSED(deselected);
    QWidget *focusWidget = QApplication::focusWidget();
    if ((focusWidget && (focusWidget == ui->tableViewNetworkLumped || ui->tableViewNetworkLumped->isAncestorOf(focusWidget))) ||
        ui->tableViewNetworkLumped->hasFocus() || ui->tableViewNetworkLumped->viewport()->hasFocus()) {
        m_lastSelectionOrigin = SelectionOrigin::Lumped;
    }
    updateGraphSelectionFromTables();
}

void MainWindow::onNetworkCascadeSelectionChanged(const QItemSelection &selected, const QItemSelection &deselected)
{
    Q_UNUSED(selected);
    Q_UNUSED(deselected);
    QWidget *focusWidget = QApplication::focusWidget();
    if ((focusWidget && (focusWidget == ui->tableViewCascade || ui->tableViewCascade->isAncestorOf(focusWidget))) ||
        ui->tableViewCascade->hasFocus() || ui->tableViewCascade->viewport()->hasFocus()) {
        m_lastSelectionOrigin = SelectionOrigin::Cascade;
    }
    updateGraphSelectionFromTables();
}

void MainWindow::onColorColumnClicked(const QModelIndex &index)
{
    if (index.column() != 1)
        return;

    QAbstractItemModel* abstractModel = const_cast<QAbstractItemModel*>(index.model());
    QStandardItemModel* model = qobject_cast<QStandardItemModel*>(abstractModel);
    if (!model)
        return;

    const bool cascadeModel = (model == m_network_cascade_model);

    Network* network = nullptr;
    if (cascadeModel) {
        network = m_cascade;
    } else {
        QStandardItem* idItem = model->item(index.row(), 0);
        if (!idItem)
            return;
        quintptr net_ptr_val = idItem->data(Qt::UserRole).value<quintptr>();
        network = reinterpret_cast<Network*>(net_ptr_val);
        if (!network)
            return;
    }

    ParameterStyleDialog dialog(network, this);
    if (dialog.exec() != QDialog::Accepted)
        return;

    const QString parameterKey = dialog.selectedParameter();
    const QColor color = dialog.selectedColor();
    const int width = dialog.selectedWidth();
    const Qt::PenStyle style = dialog.selectedStyle();

    if (dialog.applyToAllParameters()) {
        if (color.isValid())
            network->setColor(color);
        const QStringList parameters = network->parameterNames();
        for (const QString& param : parameters) {
            network->setParameterColor(param, color);
            network->setParameterWidth(param, width);
            network->setParameterStyle(param, style);
        }
    } else {
        network->setParameterColor(parameterKey, color);
        network->setParameterWidth(parameterKey, width);
        network->setParameterStyle(parameterKey, style);
    }

    if (dialog.applyToAllParameters()) {
        if (network == m_cascade) {
            updateCascadeColorColumn();
        } else {
            auto updateColor = [&](NetworkItemModel* m, bool isCascadeModel){
                if (!m)
                    return;
                for (int r = 0; r < m->rowCount(); ++r) {
                    QStandardItem* item = m->item(r, 0);
                    if (!item)
                        continue;
                    quintptr ptrVal = item->data(Qt::UserRole).value<quintptr>();
                    if (reinterpret_cast<Network*>(ptrVal) == network) {
                        if (isCascadeModel)
                            continue;
                        if (QStandardItem* colorItem = m->item(r, ColumnColor))
                            colorItem->setBackground(color);
                    }
                }
            };
            updateColor(m_network_files_model, false);
            updateColor(m_network_lumped_model, false);
            updateColor(m_network_cascade_model, true);
        }
    }
    updatePlots();
}

void MainWindow::updateGraphSelectionFromTables()
{
    QSet<Network*> selectedNetworks;
    auto collect = [&](QTableView *view, NetworkItemModel *model) {
        if (!view || !model)
            return;
        QItemSelectionModel *selectionModel = view->selectionModel();
        if (!selectionModel)
            return;

        const QModelIndexList rows = selectionModel->selectedRows();
        for (const QModelIndex &index : rows) {
            if (!index.isValid())
                continue;
            const int row = index.row();
            if (row < 0 || row >= model->rowCount())
                continue;
            QStandardItem *idItem = model->item(row, 0);
            if (!idItem)
                continue;

            quintptr ptrVal = idItem->data(Qt::UserRole).value<quintptr>();
            Network *network = reinterpret_cast<Network*>(ptrVal);
            if (network)
                selectedNetworks.insert(network);
        }
    };

    collect(ui->tableViewNetworkFiles, m_network_files_model);
    collect(ui->tableViewNetworkLumped, m_network_lumped_model);
    collect(ui->tableViewCascade, m_network_cascade_model);

    QSet<quintptr> selectedDifferences;
    for (const auto &row : ui->tableViewNetworkFiles->selectionModel()->selectedRows()) {
        const auto id = row.data(DifferenceRole).value<quintptr>();
        if (id)
            selectedDifferences.insert(id);
    }

    for (int i = 0; i < ui->widgetGraph->plottableCount(); ++i) {
        auto *graph = ui->widgetGraph->plottable(i);
        Network *network = reinterpret_cast<Network*>(graph->property("network_ptr").value<quintptr>());
        if ((network && selectedNetworks.contains(network)) ||
            selectedDifferences.contains(reinterpret_cast<quintptr>(graph))) {
            if (auto *data = graph->interface1D())
                graph->setSelection(QCPDataSelection(QCPDataRange(0, data->dataCount())));
        } else {
            graph->setSelection(QCPDataSelection());
        }
    }
    ui->widgetGraph->replot();
    m_plot_manager->selectionChanged();
}

bool MainWindow::nearlyEqual(double lhs, double rhs)
{
    double scale = std::max({1.0, std::abs(lhs), std::abs(rhs)});
    return std::abs(lhs - rhs) <= scale * 1e-12;
}

bool MainWindow::applyGateSettingsFromUi()
{
    Network::TimeGateSettings previous = Network::timeGateSettings();
    Network::TimeGateSettings settings = previous;
    settings.enabled = ui->checkBoxGate->isChecked();

    auto parseValue = [](QLineEdit *edit, double fallback) {
        bool ok = false;
        double value = edit->text().trimmed().toDouble(&ok);
        return ok ? value : fallback;
    };

    settings.window = static_cast<TDRCalculator::WindowType>(ui->comboBoxTdrWindow->currentIndex());

    double start = parseValue(ui->lineEditGateStart, previous.startDistance);
    double stop = parseValue(ui->lineEditGateStop, previous.stopDistance);
    double epsilon = parseValue(ui->lineEditEpsilonR, previous.epsilonR);

    if (!(start >= 0.0))
        start = 0.0;
    if (!(stop >= 0.0))
        stop = 0.0;
    if (stop < start)
        stop = start;
    if (!(epsilon > 0.0))
        epsilon = previous.epsilonR;
    epsilon = std::max(1.0, epsilon);

    settings.startDistance = start;
    settings.stopDistance = stop;
    settings.epsilonR = epsilon;

    bool changed = settings.window != previous.window
            || settings.enabled != previous.enabled
            || !nearlyEqual(settings.startDistance, previous.startDistance)
            || !nearlyEqual(settings.stopDistance, previous.stopDistance)
            || !nearlyEqual(settings.epsilonR, previous.epsilonR);

    if (changed)
        Network::setTimeGateSettings(settings);

    return changed;
}

void MainWindow::refreshGateControls()
{
    Network::TimeGateSettings settings = Network::timeGateSettings();

    {
        QSignalBlocker windowBlocker(ui->comboBoxTdrWindow);
        ui->comboBoxTdrWindow->setCurrentIndex(static_cast<int>(settings.window));
    }
    {
        QSignalBlocker blocker(ui->lineEditGateStart);
        ui->lineEditGateStart->setText(Network::formatEngineering(settings.startDistance, false));
    }
    {
        QSignalBlocker blocker(ui->lineEditGateStop);
        ui->lineEditGateStop->setText(Network::formatEngineering(settings.stopDistance, false));
    }
    {
        QSignalBlocker blocker(ui->lineEditEpsilonR);
        ui->lineEditEpsilonR->setText(QString::number(settings.epsilonR, 'g', 6));
    }
}

void MainWindow::refreshNetworkFrequencyControls()
{
    if (!ui)
        return;

    {
        QSignalBlocker blocker(ui->lineEditFminNetworks);
        ui->lineEditFminNetworks->setText(Network::formatEngineering(m_networkFrequencyMin));
    }
    {
        QSignalBlocker blocker(ui->lineEditFmaxNetworks);
        ui->lineEditFmaxNetworks->setText(Network::formatEngineering(m_networkFrequencyMax));
    }
    {
        QSignalBlocker blocker(ui->lineEditNpointsNetworks);
        ui->lineEditNpointsNetworks->setText(QString::number(std::max(m_networkFrequencyPoints, 2)));
    }
}

void MainWindow::updateNetworkFrequencySettings(double fmin, double fmax, int pointCount, bool manualOverride)
{
    if (pointCount < 2)
        pointCount = 2;

    m_networkFrequencyMin = fmin;
    m_networkFrequencyMax = fmax;
    m_networkFrequencyPoints = pointCount;

    if (m_cascade) {
        m_cascade->setFrequencyRange(fmin, fmax, manualOverride);
        m_cascade->setPointCount(pointCount);

        const QList<Network*>& cascadeNetworks = m_cascade->getNetworks();
        for (Network* network : cascadeNetworks) {
            if (auto lumped = dynamic_cast<NetworkLumped*>(network)) {
                lumped->setFmin(fmin);
                lumped->setFmax(fmax);
                lumped->setPointCount(pointCount);
            }
        }
    }

    for (Network* network : std::as_const(m_networks)) {
        if (auto lumped = dynamic_cast<NetworkLumped*>(network)) {
            lumped->setFmin(fmin);
            lumped->setFmax(fmax);
            lumped->setPointCount(pointCount);
        }
    }
}

bool MainWindow::applyNetworkFrequencySettingsFromUi()
{
    const double previousFmin = m_networkFrequencyMin;
    const double previousFmax = m_networkFrequencyMax;
    const int previousPoints = m_networkFrequencyPoints;

    auto parseValue = [](QLineEdit *edit, double fallback) {
        bool ok = false;
        double value = edit->text().trimmed().toDouble(&ok);
        return ok ? value : fallback;
    };

    double fmin = parseValue(ui->lineEditFminNetworks, previousFmin);
    double fmax = parseValue(ui->lineEditFmaxNetworks, previousFmax);

    bool pointsOk = false;
    int points = ui->lineEditNpointsNetworks->text().trimmed().toInt(&pointsOk);
    if (!pointsOk)
        points = previousPoints;

    if (!(fmin > 0.0))
        fmin = previousFmin;
    if (!(fmax > 0.0))
        fmax = previousFmax;
    if (points < 2)
        points = previousPoints > 1 ? previousPoints : 2;

    bool fminChanged = !nearlyEqual(fmin, previousFmin);
    bool fmaxChanged = !nearlyEqual(fmax, previousFmax);

    if (fmax <= fmin) {
        if (fminChanged && !fmaxChanged) {
            double step = std::max(std::abs(fmin) * 0.1, 1.0);
            fmax = fmin + step;
        } else if (fmaxChanged && !fminChanged) {
            double step = std::max(std::abs(fmax) * 0.1, 1.0);
            fmin = std::max(fmax - step, 0.0);
            if (fmin <= 0.0)
                fmin = previousFmin;
        } else {
            fmin = previousFmin;
            fmax = previousFmax;
        }
    }

    bool changed = !nearlyEqual(fmin, previousFmin)
            || !nearlyEqual(fmax, previousFmax)
            || points != previousPoints;

    if (changed)
        updateNetworkFrequencySettings(fmin, fmax, points);

    return changed;
}


void MainWindow::on_actionOpen_triggered()
{
    QStringList filePaths = QFileDialog::getOpenFileNames(
        this,
        tr("Open S-Parameter File"),
        "",
        tr("Touchstone files (*.s*p);;All files (*.*)"));
    if (!filePaths.isEmpty()) {
        processFiles(filePaths);
    }
}

void MainWindow::dragEnterEvent(QDragEnterEvent *event)
{
    if (!droppedTouchstoneFiles(event->mimeData()).isEmpty())
        event->acceptProposedAction();
}

void MainWindow::dragMoveEvent(QDragMoveEvent *event)
{
    event->acceptProposedAction();
}

void MainWindow::dropEvent(QDropEvent *event)
{
    const QStringList files = droppedTouchstoneFiles(event->mimeData());
    if (files.isEmpty())
        return;
    event->acceptProposedAction();
    processFiles(files);
}

void MainWindow::onSaveCascadeTriggered()
{
    if (!m_cascade || m_cascade->getNetworks().isEmpty()) {
        QMessageBox::information(this,
                                 tr("Save Cascade"),
                                 tr("There are no networks in the cascade to save."));
        return;
    }

    const QString selectedPath = QFileDialog::getSaveFileName(
        this,
        tr("Save Cascaded Result"),
        QString(),
        tr("Touchstone files (*.s2p);;All files (*.*)"));

    if (selectedPath.isEmpty())
        return;

    const Eigen::VectorXd freq = cascadeFrequencyVector();
    if (freq.size() == 0) {
        QMessageBox::critical(this,
                              tr("Save Cascade"),
                              tr("Cannot save cascade: no frequency points available."));
        return;
    }

    QString savedPath;
    QString errorMessage;
    if (!saveCascadeToFile(*m_cascade, freq, selectedPath, &savedPath, &errorMessage)) {
        if (errorMessage.isEmpty())
            errorMessage = tr("Failed to save cascade.");
        QMessageBox::critical(this, tr("Save Cascade"), errorMessage);
        return;
    }

    if (QStatusBar *bar = statusBar())
        bar->showMessage(tr("Cascade saved to \"%1\"").arg(QDir::toNativeSeparators(savedPath)), 5000);
}

void MainWindow::on_pushButtonAutoscale_clicked()
{
    m_plot_manager->autoscale();
}

void MainWindow::on_checkBoxLegend_checkStateChanged(const Qt::CheckState &arg1)
{
    ui->widgetGraph->legend->setVisible(arg1 == Qt::Checked);
    ui->widgetGraph->replot();
}

void MainWindow::on_checkBox_checkStateChanged(const Qt::CheckState &arg1)
{
    if (arg1 == Qt::Checked) {
        m_plot_manager->setXAxisScaleType(QCPAxis::stLogarithmic);
    } else {
        m_plot_manager->setXAxisScaleType(QCPAxis::stLinear);
    }
    ui->widgetGraph->replot();
}

void MainWindow::on_checkBoxS11_checkStateChanged(const Qt::CheckState &arg1)
{
    Q_UNUSED(arg1);
    updatePlots();
}

void MainWindow::syncDifferenceRows()
{
    QHash<quintptr, QCPGraph *> differences;
    for (int i = 0; i < ui->widgetGraph->graphCount(); ++i) {
        auto *graph = ui->widgetGraph->graph(i);
        if (graph->property("math_plot").toBool())
            differences.insert(reinterpret_cast<quintptr>(graph), graph);
    }
    for (int row = m_network_files_model->rowCount() - 1; row >= 0; --row) {
        auto *item = m_network_files_model->item(row, 0);
        const auto id = item->data(DifferenceRole).value<quintptr>();
        if (!id)
            continue;
        if (auto *graph = differences.take(id))
            m_network_files_model->item(row, 2)->setText(graph->name());
        else
            m_network_files_model->removeRow(row);
    }
    const bool rowsAdded = !differences.isEmpty();
    for (int i = 0; i < ui->widgetGraph->graphCount(); ++i) {
        auto *graph = ui->widgetGraph->graph(i);
        const auto id = reinterpret_cast<quintptr>(graph);
        if (!differences.contains(id))
            continue;
        auto *check = new QStandardItem;
        check->setCheckable(true);
        check->setCheckState(graph->visible() ? Qt::Checked : Qt::Unchecked);
        check->setData(QVariant::fromValue(id), DifferenceRole);
        auto *color = new QStandardItem;
        color->setBackground(graph->pen().color());
        auto *name = new QStandardItem(graph->name());
        name->setEditable(false);
        QStringList sourcePaths;
        for (const auto &source : graph->property("math_plot_source_meta").toList()) {
            auto *network = reinterpret_cast<Network *>(
                source.toMap().value("network_ptr").value<quintptr>());
            if (m_networks.contains(network)) {
                if (auto *file = qobject_cast<NetworkFile *>(network))
                    sourcePaths.append(QFileInfo(file->filePath()).absoluteFilePath());
            }
        }
        if (sourcePaths.size() == 2)
            name->setToolTip(sourcePaths.join(QStringLiteral(" - ")));
        m_network_files_model->appendRow({check, color, name});
    }
    if (rowsAdded)
        sortFileRows();
    m_fileSelectionOrder.removeIf([](const auto &index) { return !index.isValid(); });
    updateNetworkTablesGeometry();
}

void MainWindow::sortFileRows()
{
    if (m_fileSortColumn >= 0)
        m_network_files_model->sort(m_fileSortColumn, m_fileSortOrder);
}

void MainWindow::createFileDifferences()
{
    updateFileSelectionOrder();
    if (m_fileSelectionOrder.size() != 2)
        return;
    const auto first = m_fileSelectionOrder.at(0).data(Qt::UserRole).value<quintptr>();
    const auto second = m_fileSelectionOrder.at(1).data(Qt::UserRole).value<quintptr>();
    if (!first || !second)
        return;

    QHash<QString, QCPGraph *> secondGraphs;
    QList<QCPGraph *> firstGraphs;
    for (int i = 0; i < ui->widgetGraph->graphCount(); ++i) {
        auto *graph = ui->widgetGraph->graph(i);
        if (!graph->visible() || graph->property("math_plot").toBool())
            continue;
        const auto network = graph->property("network_ptr").value<quintptr>();
        if (network == first)
            firstGraphs.append(graph);
        if (network == second)
            secondGraphs.insert(graph->property("sparam_key").toString(), graph);
    }
    for (auto *graph : firstGraphs) {
        if (auto *other = secondGraphs.value(graph->property("sparam_key").toString()))
            m_plot_manager->createMathPlot(graph, other);
    }
    syncDifferenceRows();
}

void MainWindow::clearTraceSelection()
{
    m_fileSelectionOrder.clear();
    for (auto *view : {ui->tableViewNetworkFiles, ui->tableViewNetworkLumped, ui->tableViewCascade}) {
        const QSignalBlocker blocker(view->selectionModel());
        view->clearSelection();
    }
    ui->widgetGraph->deselectAll();
    m_plot_manager->selectionChanged();
}

void MainWindow::keyPressEvent(QKeyEvent *event)
{
    if (event->key() == Qt::Key_Delete) {
        QWidget *focusWidget = QApplication::focusWidget();
        auto viewHasFocus = [focusWidget](QTableView *view) {
            if (!view)
                return false;
            if (focusWidget) {
                if (focusWidget == view)
                    return true;
                if (view->isAncestorOf(focusWidget))
                    return true;
            }
            return view->hasFocus() || view->viewport()->hasFocus();
        };

        const bool focusInTable = viewHasFocus(ui->tableViewNetworkFiles) ||
            viewHasFocus(ui->tableViewNetworkLumped) || viewHasFocus(ui->tableViewCascade);
        const bool graphContext = !focusInTable &&
            (focusWidget == ui->widgetGraph || m_lastSelectionOrigin == SelectionOrigin::Graph);
        bool filesContext = viewHasFocus(ui->tableViewNetworkFiles) ||
            (!focusInTable && !graphContext && m_lastSelectionOrigin == SelectionOrigin::Files);
        bool lumpedContext = viewHasFocus(ui->tableViewNetworkLumped) ||
            (!focusInTable && !graphContext && m_lastSelectionOrigin == SelectionOrigin::Lumped);
        bool cascadeContext = viewHasFocus(ui->tableViewCascade) ||
            (!focusInTable && !graphContext && m_lastSelectionOrigin == SelectionOrigin::Cascade);

        bool plotsNeedUpdate = false;
        bool networksChanged = false;
        bool cascadeChanged = false;

        auto uncheckInModel = [](NetworkItemModel *model, Network *network) {
            if (!model || !network)
                return;
            for (int r = 0; r < model->rowCount(); ++r) {
                QStandardItem *item = model->item(r, 0);
                if (!item)
                    continue;
                quintptr ptrVal = item->data(Qt::UserRole).value<quintptr>();
                if (reinterpret_cast<Network *>(ptrVal) == network) {
                    if (item->checkState() != Qt::Unchecked) {
                        item->setCheckState(Qt::Unchecked);
                    }
                    break;
                }
            }
        };

        if (graphContext) {
            if (m_plot_manager->removeSelectedMathPlots())
                plotsNeedUpdate = true;
            const auto plottables = ui->widgetGraph->selectedPlottables();
            QSet<Network*> networksToHide;
            bool cascadeGraphSelected = false;
            for (QCPAbstractPlottable *plottable : plottables) {
                if (!plottable)
                    continue;
                quintptr ptrVal = plottable->property("network_ptr").value<quintptr>();
                Network *network = reinterpret_cast<Network*>(ptrVal);
                if (!network)
                    continue;
                if (network == m_cascade) {
                    cascadeGraphSelected = true;
                    continue;
                }
                networksToHide.insert(network);
            }

            for (Network *network : std::as_const(networksToHide)) {
                if (!network)
                    continue;
                network->setVisible(false);
                uncheckInModel(m_network_files_model, network);
                uncheckInModel(m_network_lumped_model, network);
                plotsNeedUpdate = true;
            }

            if (cascadeGraphSelected && m_cascade) {
                const QList<Network*> cascadeNetworks = m_cascade->getNetworks();
                for (Network *network : cascadeNetworks) {
                    if (!network)
                        continue;
                    network->setActive(false);
                    uncheckInModel(m_network_cascade_model, network);
                }
                plotsNeedUpdate = true;
                cascadeChanged = true;
            }
        }

        if (filesContext && ui->tableViewNetworkFiles->selectionModel()) {
            const QSignalBlocker blocker(ui->tableViewNetworkFiles->selectionModel());
            QModelIndexList selectedRows = ui->tableViewNetworkFiles->selectionModel()->selectedRows();
            if (!selectedRows.isEmpty()) {
                std::sort(selectedRows.begin(), selectedRows.end(),
                          [](const QModelIndex &a, const QModelIndex &b) { return a.row() > b.row(); });

                for (const QModelIndex &index : selectedRows) {
                    QStandardItem *item = m_network_files_model->item(index.row(), 0);
                    if (!item)
                        continue;
                    quintptr ptrVal = item->data(Qt::UserRole).value<quintptr>();
                    Network *network = reinterpret_cast<Network*>(ptrVal);
                    if (!network) {
                        const auto id = item->data(DifferenceRole).value<quintptr>();
                        for (int i = 0; id && i < ui->widgetGraph->graphCount(); ++i) {
                            auto *graph = ui->widgetGraph->graph(i);
                            if (reinterpret_cast<quintptr>(graph) == id && graph->property("math_plot").toBool()) {
                                plotsNeedUpdate |= m_plot_manager->removeMathPlot(graph);
                                break;
                            }
                        }
                        continue;
                    }

                    m_network_files_model->removeRow(index.row());
                    m_networks.removeOne(network);
                    delete network;
                    networksChanged = true;
                }
            }
        }

        if (lumpedContext && ui->tableViewNetworkLumped->selectionModel()) {
            QModelIndexList selectedRows = ui->tableViewNetworkLumped->selectionModel()->selectedRows();
            for (const QModelIndex &index : selectedRows) {
                QStandardItem *item = m_network_lumped_model->item(index.row(), 0);
                if (!item)
                    continue;
                quintptr ptrVal = item->data(Qt::UserRole).value<quintptr>();
                Network *network = reinterpret_cast<Network*>(ptrVal);
                if (!network)
                    continue;

                network->setVisible(false);
                if (item->checkState() != Qt::Unchecked) {
                    item->setCheckState(Qt::Unchecked);
                }
                plotsNeedUpdate = true;
            }
        }

        if (cascadeContext && ui->tableViewCascade->selectionModel()) {
            QModelIndexList selectedRows = ui->tableViewCascade->selectionModel()->selectedRows();
            if (!selectedRows.isEmpty()) {
                std::sort(selectedRows.begin(), selectedRows.end(),
                          [](const QModelIndex &a, const QModelIndex &b) { return a.row() > b.row(); });

                for (const QModelIndex &index : selectedRows) {
                    QStandardItem *item = m_network_cascade_model->item(index.row(), 0);
                    if (!item)
                        continue;
                    quintptr ptrVal = item->data(Qt::UserRole).value<quintptr>();
                    Network *network = reinterpret_cast<Network*>(ptrVal);
                    if (!network)
                        continue;

                    int cascadeIndex = m_cascade->getNetworks().indexOf(network);
                    if (cascadeIndex >= 0) {
                        m_cascade->removeNetwork(cascadeIndex);
                        cascadeChanged = true;
                    }
                    if (network->parent() == m_cascade) {
                        delete network;
                    }
                    m_network_cascade_model->removeRow(index.row());
                    plotsNeedUpdate = true;
                    cascadeChanged = true;
                }
            }
        }

        if (networksChanged) {
            m_plot_manager->setNetworks(m_networks);
            plotsNeedUpdate = true;
        }

        if (plotsNeedUpdate) {
            updatePlots();
        }

        if (cascadeChanged) {
            updateCascadeStatusIcons();
        }

        event->accept();
        return;
    } else if (event->key() == Qt::Key_Minus) {
        auto *files = ui->tableViewNetworkFiles;
        auto *focus = QApplication::focusWidget();
        if (focus == files || (focus && files->isAncestorOf(focus)) ||
            (focus != ui->widgetGraph && m_lastSelectionOrigin == SelectionOrigin::Files))
            createFileDifferences();
        else {
            m_plot_manager->createMathPlot();
            syncDifferenceRows();
        }
        event->accept();
        return;
    }
    QMainWindow::keyPressEvent(event);
}

void MainWindow::on_checkBoxS21_checkStateChanged(const Qt::CheckState &arg1)
{
    Q_UNUSED(arg1);
    updatePlots();
}

void MainWindow::on_checkBoxS12_checkStateChanged(const Qt::CheckState &arg1)
{
    Q_UNUSED(arg1);
    updatePlots();
}

void MainWindow::on_checkBoxS22_checkStateChanged(const Qt::CheckState &arg1)
{
    Q_UNUSED(arg1);
    updatePlots();
}

void MainWindow::on_checkBoxS31_checkStateChanged(const Qt::CheckState &arg1)
{
    Q_UNUSED(arg1);
    updatePlots();
}

void MainWindow::on_checkBoxS32_checkStateChanged(const Qt::CheckState &arg1)
{
    Q_UNUSED(arg1);
    updatePlots();
}

void MainWindow::on_checkBoxS13_checkStateChanged(const Qt::CheckState &arg1)
{
    Q_UNUSED(arg1);
    updatePlots();
}

void MainWindow::on_checkBoxS23_checkStateChanged(const Qt::CheckState &arg1)
{
    Q_UNUSED(arg1);
    updatePlots();
}

void MainWindow::on_checkBoxS33_checkStateChanged(const Qt::CheckState &arg1)
{
    Q_UNUSED(arg1);
    updatePlots();
}

void MainWindow::on_checkBoxPhase_checkStateChanged(const Qt::CheckState &arg1)
{
    Q_UNUSED(arg1);
    if (ui->checkBoxPhase->isChecked()) {
        ui->checkBoxVSWR->setChecked(false);
        ui->checkBoxSmith->setChecked(false);
        ui->checkBoxTDR->setChecked(false);
        ui->checkBoxGroupDelay->setChecked(false);
    }
    updatePlots();
}

void MainWindow::on_checkBoxPhaseUnwrap_stateChanged(int state)
{
    applyPhaseUnwrapSetting(state == Qt::Checked);
    if (ui->checkBoxPhase->isChecked() || ui->checkBoxGroupDelay->isChecked())
        updatePlots();
}

void MainWindow::on_checkBoxGroupDelay_checkStateChanged(const Qt::CheckState &arg1)
{
    Q_UNUSED(arg1);
    if (ui->checkBoxGroupDelay->isChecked()) {
        ui->checkBoxPhase->setChecked(false);
        ui->checkBoxVSWR->setChecked(false);
        ui->checkBoxSmith->setChecked(false);
        ui->checkBoxTDR->setChecked(false);
    }
    updatePlots();
}

void MainWindow::on_checkBoxVSWR_checkStateChanged(const Qt::CheckState &arg1)
{
    Q_UNUSED(arg1);
    if (ui->checkBoxVSWR->isChecked()) {
        ui->checkBoxPhase->setChecked(false);
        ui->checkBoxSmith->setChecked(false);
        ui->checkBoxTDR->setChecked(false);
        ui->checkBoxGroupDelay->setChecked(false);
    }
    updatePlots();
}

void MainWindow::on_checkBoxSmith_checkStateChanged(const Qt::CheckState &arg1)
{
    Q_UNUSED(arg1);
    if (ui->checkBoxSmith->isChecked()) {
        ui->checkBoxPhase->setChecked(false);
        ui->checkBoxVSWR->setChecked(false);
        ui->checkBoxTDR->setChecked(false);
        ui->checkBoxGroupDelay->setChecked(false);
    }
    updatePlots();
}

void MainWindow::on_checkBoxTDR_checkStateChanged(const Qt::CheckState &arg1)
{
    Q_UNUSED(arg1);
    if (ui->checkBoxTDR->isChecked()) {
        ui->checkBoxPhase->setChecked(false);
        ui->checkBoxVSWR->setChecked(false);
        ui->checkBoxSmith->setChecked(false);
        ui->checkBoxGroupDelay->setChecked(false);
        if (ui->checkBox->isChecked()) {
            ui->checkBox->setChecked(false);
        }
    }
    updatePlots();
}

void MainWindow::on_checkBoxGate_stateChanged(int state)
{
    Q_UNUSED(state);
    bool changed = applyGateSettingsFromUi();
    refreshGateControls();
    if (changed)
        updatePlots();
}

void MainWindow::on_lineEditGateStart_editingFinished()
{
    bool changed = applyGateSettingsFromUi();
    refreshGateControls();
    if (changed)
        updatePlots();
}

void MainWindow::on_lineEditGateStop_editingFinished()
{
    bool changed = applyGateSettingsFromUi();
    refreshGateControls();
    if (changed)
        updatePlots();
}

void MainWindow::on_lineEditEpsilonR_editingFinished()
{
    bool changed = applyGateSettingsFromUi();
    refreshGateControls();
    if (changed)
        updatePlots();
}

void MainWindow::on_lineEditFminNetworks_editingFinished()
{
    bool changed = applyNetworkFrequencySettingsFromUi();
    refreshNetworkFrequencyControls();
    if (changed)
        updatePlots();
}

void MainWindow::on_lineEditFmaxNetworks_editingFinished()
{
    bool changed = applyNetworkFrequencySettingsFromUi();
    refreshNetworkFrequencyControls();
    if (changed)
        updatePlots();
}

void MainWindow::on_lineEditNpointsNetworks_editingFinished()
{
    bool changed = applyNetworkFrequencySettingsFromUi();
    refreshNetworkFrequencyControls();
    if (changed)
        updatePlots();
}

void MainWindow::on_lineEditMouseWheelMult_editingFinished()
{
    constexpr double minMultiplier = 1.0001;
    constexpr double maxMultiplier = 10.0;

    bool ok = false;
    double value = ui->lineEditMouseWheelMult->text().trimmed().toDouble(&ok);
    if (!ok)
        value = m_mouseWheelMultiplier;

    value = std::clamp(value, minMultiplier, maxMultiplier);
    m_mouseWheelMultiplier = value;

    QSignalBlocker blocker(ui->lineEditMouseWheelMult);
    ui->lineEditMouseWheelMult->setText(QString::number(m_mouseWheelMultiplier, 'g', 6));
}

bool MainWindow::eventFilter(QObject *obj, QEvent *event)
{
    if (event->type() == QEvent::DragEnter) {
        auto *drag = static_cast<QDragEnterEvent *>(event);
        if (!droppedTouchstoneFiles(drag->mimeData()).isEmpty()) {
            // Let the window handle file drops over children such as editable fields.
            drag->ignore();
            return true;
        }
    }
    if (obj == ui->widgetGraph) {
        if (event->type() == QEvent::MouseButtonPress) {
            m_plotPressPosition = static_cast<QMouseEvent *>(event)->position().toPoint();
        } else if (event->type() == QEvent::MouseButtonRelease) {
            const auto *mouse = static_cast<QMouseEvent *>(event);
            const auto pos = mouse->position().toPoint();
            auto *plot = ui->widgetGraph;
            if (mouse->button() == Qt::LeftButton && mouse->modifiers() == Qt::NoModifier &&
                (pos - m_plotPressPosition).manhattanLength() < QApplication::startDragDistance() &&
                plot->axisRect()->rect().contains(pos) && !(plot->legend->visible() && plot->legend->rect().contains(pos)) &&
                !plot->plottableAt(pos, true) && !plot->itemAt(pos))
                clearTraceSelection();
        }
    }
    if (obj == ui->tableViewNetworkFiles->viewport() && event->type() == QEvent::MouseButtonPress) {
        const auto *mouse = static_cast<QMouseEvent *>(event);
        if (mouse->button() == Qt::LeftButton &&
            !ui->tableViewNetworkFiles->indexAt(mouse->position().toPoint()).isValid())
            clearTraceSelection();
    }
    if (event->type() == QEvent::Wheel) {
        if (obj == ui->lineEditMouseWheelMult)
            return true;
        if (obj == ui->lineEditFminNetworks || obj == ui->lineEditFmaxNetworks) {
            QWheelEvent *wheelEvent = static_cast<QWheelEvent*>(event);
            if (wheelEvent->angleDelta().y() == 0)
                return true;

            QLineEdit *edit = qobject_cast<QLineEdit*>(obj);
            if (!edit)
                return QMainWindow::eventFilter(obj, event);

            const double fallback = (obj == ui->lineEditFminNetworks)
                    ? m_networkFrequencyMin
                    : m_networkFrequencyMax;

            bool ok = false;
            double value = edit->text().trimmed().toDouble(&ok);
            if (!ok)
                value = fallback;

            const double magnitude = std::max(std::abs(value), 1.0);
            const double step = magnitude * 0.1;
            if (wheelEvent->angleDelta().y() > 0)
                value += step;
            else if (wheelEvent->angleDelta().y() < 0) {
                value -= step;
                if (value < 0.0)
                    value = 0.0;
            }

            {
                QSignalBlocker blocker(edit);
                edit->setText(Network::formatEngineering(value));
            }

            bool changed = applyNetworkFrequencySettingsFromUi();
            refreshNetworkFrequencyControls();
            if (changed)
                updatePlots();
            return true;
        }

        if (obj == ui->lineEditNpointsNetworks) {
            QWheelEvent *wheelEvent = static_cast<QWheelEvent*>(event);
            if (wheelEvent->angleDelta().y() == 0)
                return true;

            int fallback = m_networkFrequencyPoints > 1 ? m_networkFrequencyPoints : 2;
            bool ok = false;
            int value = ui->lineEditNpointsNetworks->text().trimmed().toInt(&ok);
            if (!ok)
                value = fallback;

            int step = std::max(value / 10, 1);
            if (wheelEvent->angleDelta().y() > 0)
                value += step;
            else if (wheelEvent->angleDelta().y() < 0)
                value = std::max(2, value - step);

            {
                QSignalBlocker blocker(ui->lineEditNpointsNetworks);
                ui->lineEditNpointsNetworks->setText(QString::number(value));
            }

            bool changed = applyNetworkFrequencySettingsFromUi();
            refreshNetworkFrequencyControls();
            if (changed)
                updatePlots();
            return true;
        }

        if (obj == ui->lineEditGateStart || obj == ui->lineEditGateStop) {
            QWheelEvent *wheelEvent = static_cast<QWheelEvent*>(event);
            if (wheelEvent->angleDelta().y() == 0)
                return true;

            QLineEdit *edit = qobject_cast<QLineEdit*>(obj);
            if (!edit)
                return QMainWindow::eventFilter(obj, event);

            Network::TimeGateSettings settings = Network::timeGateSettings();
            const double fallback = (obj == ui->lineEditGateStop)
                    ? settings.stopDistance
                    : settings.startDistance;

            bool ok = false;
            double value = edit->text().trimmed().toDouble(&ok);
            if (!ok || !std::isfinite(value))
                value = fallback;

            const double magnitude = std::max(std::abs(value), 1e-3);
            const double step = magnitude * 0.1;
            if (wheelEvent->angleDelta().y() > 0)
                value += step;
            else if (wheelEvent->angleDelta().y() < 0) {
                value -= step;
                if (value < 0.0)
                    value = 0.0;
            }

            {
                QSignalBlocker blocker(edit);
                edit->setText(Network::formatEngineering(value, false));
            }

            bool changed = applyGateSettingsFromUi();
            refreshGateControls();
            if (changed)
                updatePlots();
            return true;
        }

        auto handleValueWheel = [&](QTableView *view, NetworkItemModel *model, bool cascadeView) -> bool {
            QWheelEvent *wheelEvent = static_cast<QWheelEvent*>(event);
            QModelIndex index = view->indexAt(wheelEvent->position().toPoint());
            if (!index.isValid())
                return false;

            const int column = index.column();
            const int row = index.row();

            if (cascadeView && (column == ColumnTo || column == ColumnFrom)) {
                if (!m_cascade)
                    return false;
                if (row < 0 || row >= m_cascade->getNetworks().size())
                    return false;

                int step = 0;
                if (wheelEvent->angleDelta().y() > 0)
                    step = 1;
                else if (wheelEvent->angleDelta().y() < 0)
                    step = -1;
                if (step == 0)
                    return false;

                QStandardItem *valueItem = model->item(row, column);
                if (!valueItem)
                    return false;

                bool ok = false;
                int value = valueItem->text().toInt(&ok);
                if (!ok) {
                    const auto selection = m_cascade->networkPortSelection(row);
                    value = (column == ColumnTo) ? selection.first : selection.second;
                }

                valueItem->setText(QString::number(value + step));
                wheelEvent->accept();
                return true;
            }

            if (!isParameterValueColumn(column))
                return false;

            int parameterIndex = parameterIndexFromColumn(column);
            if (parameterIndex < 0)
                return false;

            QStandardItem *ptrItem = model->item(row, 0);
            QStandardItem *valueItem = model->item(row, column);
            if (!ptrItem || !valueItem)
                return false;

            quintptr ptrVal = ptrItem->data(Qt::UserRole).value<quintptr>();
            Network *network_base = reinterpret_cast<Network*>(ptrVal);
            auto network = dynamic_cast<NetworkLumped*>(network_base);
            if (!network || parameterIndex >= network->parameterCount())
                return false;

            bool ok = false;
            double val = valueItem->text().toDouble(&ok);
            if (ok) {
                const double multiplier = m_mouseWheelMultiplier;
                if (wheelEvent->angleDelta().y() > 0)
                    val *= multiplier;
                else if (wheelEvent->angleDelta().y() < 0)
                    val /= multiplier;
                valueItem->setText(Network::formatEngineering(val, false));
            }
            return true;
        };

        if (obj == ui->tableViewNetworkLumped->viewport()) {
            if (handleValueWheel(ui->tableViewNetworkLumped, m_network_lumped_model, false))
                return true;
        } else if (obj == ui->tableViewCascade->viewport()) {
            if (handleValueWheel(ui->tableViewCascade, m_network_cascade_model, true))
                return true;
        }
    }
    return QMainWindow::eventFilter(obj, event);
}
