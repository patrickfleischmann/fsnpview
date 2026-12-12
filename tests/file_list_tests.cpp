#include "mainwindow.h"
#include "qcustomplot.h"

#include <QApplication>
#include <QCheckBox>
#include <QDir>
#include <QDragEnterEvent>
#include <QFile>
#include <QHeaderView>
#include <QKeyEvent>
#include <QLineEdit>
#include <QMouseEvent>
#include <QMimeData>
#include <QPushButton>
#include <QTableView>
#include <QTemporaryDir>
#include <QToolBar>
#include <QUrl>

#include <cmath>
#include <iostream>

namespace {
bool verify(bool condition, const char *message)
{
    if (!condition)
        std::cerr << message << '\n';
    return condition;
}

void key(QWidget &widget, int code)
{
    QKeyEvent press(QEvent::KeyPress, code, Qt::NoModifier);
    QApplication::sendEvent(&widget, &press);
}

void click(QWidget *widget, const QPoint &pos, Qt::KeyboardModifiers modifiers = Qt::NoModifier)
{
    const auto global = widget->mapToGlobal(pos);
    QMouseEvent press(QEvent::MouseButtonPress, pos, global, Qt::LeftButton, Qt::LeftButton, modifiers);
    QMouseEvent release(QEvent::MouseButtonRelease, pos, global, Qt::LeftButton, Qt::NoButton, modifiers);
    QApplication::sendEvent(widget, &press);
    QApplication::sendEvent(widget, &release);
}

bool dropFiles(QWidget *widget, const QList<QUrl> &urls)
{
    QMimeData data;
    data.setText(urls.first().toString());
    data.setUrls(urls);
    const QPoint pos = widget->rect().center();
    QDragEnterEvent enter(pos, Qt::CopyAction, &data, Qt::LeftButton, Qt::NoModifier);
    QApplication::sendEvent(widget, &enter);
    if (!enter.isAccepted())
        return false;
    QDragMoveEvent move(pos, Qt::CopyAction, &data, Qt::LeftButton, Qt::NoModifier);
    QApplication::sendEvent(widget, &move);
    if (!move.isAccepted())
        return false;
    QDropEvent drop(pos, Qt::CopyAction, &data, Qt::LeftButton, Qt::NoModifier);
    QApplication::sendEvent(widget, &drop);
    return drop.isAccepted();
}
}

int main(int argc, char **argv)
{
    qputenv("QT_QPA_PLATFORM", "offscreen");
    QApplication app(argc, argv);
    QTemporaryDir temp;
    if (!temp.isValid())
        return 1;

    QStringList files;
    for (const auto &folder : {QStringLiteral("first"), QStringLiteral("second")}) {
        if (!QDir(temp.path()).mkdir(folder))
            return 1;
        QFile file(temp.filePath(folder + "/same.S2P"));
        if (!file.open(QIODevice::WriteOnly))
            return 1;
        const QByteArray value = files.isEmpty() ? "0.1" : "0.2";
        file.write("# Hz S RI R 50\n");
        for (int frequency : {1, 2, 3})
            file.write(QByteArray::number(frequency) + " " + value + " 0 " + value + " 0 0.1 0 0.1 0\n");
        files.append(file.fileName());
    }

    MainWindow window;
    window.show();
    app.processEvents();
    auto *table = window.findChild<QTableView *>("tableViewNetworkFiles");
    auto *all = window.findChild<QCheckBox *>("fileVisibilityCheckbox");
    auto *plot = window.findChild<QCustomPlot *>("widgetGraph");
    if (!verify(table && all && plot && !all->isEnabled(), "Empty file list header"))
        return 1;
    auto *toolbar = window.findChild<QToolBar *>("fileToolBar");
    auto *autoscale = window.findChild<QPushButton *>("pushButtonAutoscale");
    auto *legend = window.findChild<QCheckBox *>("checkBoxLegend");
    if (!verify(toolbar && toolbar->actions().size() == 2 && toolbar->width() == table->width() &&
                toolbar->mapToGlobal(QPoint()).x() == table->mapToGlobal(QPoint()).x(),
                "Open and Save toolbar stays within the file list column") ||
        !verify(autoscale && legend && autoscale->parentWidget() == legend->parentWidget() &&
                autoscale->x() >= legend->geometry().right(), "Autoscale follows Legend"))
        return 1;
    for (const auto *action : toolbar->actions()) {
        if (!verify(action->toolTip() != action->text(), "Toolbar action tooltip"))
            return 1;
    }
    window.findChild<QCheckBox *>("checkBoxS21")->setChecked(false);
    window.findChild<QCheckBox *>("checkBoxS11")->setChecked(true);
    auto *model = table->model();
    const QUrl remote(QStringLiteral("https://example.invalid/network.s2p"));
    const QUrl directory = QUrl::fromLocalFile(temp.path());
    const QString unrelated = temp.filePath("network.txt");
    if (!QFile::copy(files.at(0), unrelated))
        return 1;
    const QUrl textFile = QUrl::fromLocalFile(unrelated);
    if (!verify(!dropFiles(plot, {remote, directory, textFile}) && model->rowCount() == 0,
                "Ignore drops without local Touchstone files") ||
        !verify(dropFiles(window.findChild<QLineEdit *>("lineEditFminNetworks"),
                          {QUrl::fromLocalFile(files.at(0)), remote,
                           QUrl::fromLocalFile(files.at(1)), directory, textFile}),
                "Open each local Touchstone file dropped over an editable field"))
        return 1;
    autoscale->click();
    if (!verify(model->rowCount() == 2 && all->checkState() == Qt::Checked &&
                model->headerData(3, Qt::Horizontal).toString() == "Folder" &&
                model->headerData(4, Qt::Horizontal).toString() == "fmin" &&
                model->index(0, 3).data().toString() == "first" &&
                model->index(1, 3).data().toString() == "second" &&
                model->index(1, 3).data(Qt::ToolTipRole).toString() == files.at(1),
                "Folder names and paths for identical filenames"))
        return 1;

    all->click();
    if (!verify(plot->graphCount() == 0 && all->checkState() == Qt::Unchecked, "Hide all"))
        return 1;
    table->selectRow(0);
    const QPointF empty = plot->axisRect()->rect().center();
    QMouseEvent press(QEvent::MouseButtonPress, empty, empty, Qt::LeftButton, Qt::LeftButton, Qt::NoModifier);
    QMouseEvent release(QEvent::MouseButtonRelease, empty, empty, Qt::LeftButton, Qt::NoButton, Qt::NoModifier);
    QApplication::sendEvent(plot, &press);
    QApplication::sendEvent(plot, &release);
    if (!verify(table->selectionModel()->selectedRows().isEmpty(), "Clicking the empty plot clears hidden row selection"))
        return 1;
    model->setData(model->index(0, 0), Qt::Checked, Qt::CheckStateRole);
    if (!verify(plot->graphCount() == 1 && all->checkState() == Qt::PartiallyChecked, "Mixed visibility"))
        return 1;
    all->click();
    if (!verify(plot->graphCount() == 2 && all->checkState() == Qt::Checked, "Show all from mixed"))
        return 1;
    all->click();
    all->click();
    if (!verify(plot->graphCount() == 1 && all->checkState() == Qt::PartiallyChecked &&
                model->index(0, 0).data(Qt::CheckStateRole).toInt() == Qt::Checked &&
                model->index(1, 0).data(Qt::CheckStateRole).toInt() == Qt::Unchecked,
                "Restore the previous mix of file traces after hiding all"))
        return 1;
    all->click();

    table->setFocus();
    auto *selection = table->selectionModel();
    const auto selectRow = [&](int row) {
        selection->select(model->index(row, 0), QItemSelectionModel::Select | QItemSelectionModel::Rows);
    };
    window.findChild<QCheckBox *>("checkBoxCursorA")->setChecked(true);
    QCPItemTracer *marker = nullptr;
    for (int i = 0; i < plot->itemCount() && !marker; ++i)
        marker = qobject_cast<QCPItemTracer *>(plot->item(i));
    if (!verify(marker && marker->graph(), "Marker initially attached"))
        return 1;
    marker->setGraphKey(2);
    marker->updatePosition();
    const auto initialTarget = marker->graph();
    const QPointF initialPosition = marker->position->coords();
    selectRow(1);
    if (!verify(marker->graph() == initialTarget && marker->position->coords() == initialPosition,
                "Selecting a trace preserves the enabled cursor position"))
        return 1;

    window.findChild<QCheckBox *>("checkBoxCursorB")->setChecked(true);
    QCPItemTracer *secondMarker = nullptr;
    for (int i = 0; i < plot->itemCount() && !secondMarker; ++i) {
        auto *tracer = qobject_cast<QCPItemTracer *>(plot->item(i));
        if (tracer && tracer != marker && tracer->visible())
            secondMarker = tracer;
    }
    const auto selectedGraphs = plot->selectedGraphs();
    if (!verify(secondMarker && selectedGraphs.size() == 1 && secondMarker->graph() == selectedGraphs.first() &&
                secondMarker->graph() != initialTarget && marker->graph() == initialTarget &&
                marker->position->coords() == initialPosition,
                "Enabling the second cursor attaches only that cursor to the selected trace"))
        return 1;
    const auto selectedTarget = secondMarker->graph();
    const QPointF selectedPosition = secondMarker->position->coords();
    key(*table, Qt::Key_Escape);
    if (!verify(marker->graph() == initialTarget && marker->position->coords() == initialPosition &&
                secondMarker->graph() == selectedTarget && secondMarker->position->coords() == selectedPosition,
                "Clearing trace selection preserves both cursor positions"))
        return 1;

    selectRow(1);
    selectRow(0);
    key(*table, Qt::Key_Minus);
    if (!verify(model->rowCount() == 3 && plot->graphCount() == 3, "Difference appears in the file list"))
        return 1;
    auto *difference = plot->graph(2);
    if (!verify(std::abs(difference->data()->constBegin()->value - 20 * std::log10(2)) < 1e-6,
                "Difference uses file selection order"))
        return 1;
    key(*table, Qt::Key_Escape);
    if (!verify(selection->selectedRows().isEmpty() && plot->selectedPlottables().isEmpty() &&
                all->checkState() == Qt::Checked, "Escape clears selection and retains visibility"))
        return 1;

    selectRow(0);
    selectRow(1);
    key(*table, Qt::Key_Minus);
    if (!verify(model->rowCount() == 4 &&
                std::abs(plot->graph(3)->data()->constBegin()->value + 20 * std::log10(2)) < 1e-6,
                "Reversing file selection reverses the sign"))
        return 1;
    key(*table, Qt::Key_Escape);
    plot->setFocus();
    auto *source = plot->graph(0);
    source->setSelection(QCPDataSelection(source->data()->dataRange()));
    emit plot->selectionChangedByUser();
    key(*plot, Qt::Key_Escape);
    if (!verify(selection->selectedRows().isEmpty() && plot->selectedPlottables().isEmpty(),
                "Escape from the plot clears synchronized file rows"))
        return 1;
    table->setFocus();
    selectRow(3);
    key(*table, Qt::Key_Delete);
    if (!verify(model->rowCount() == 3 && plot->graphCount() == 3, "Remove a difference directly"))
        return 1;
    model->setData(model->index(2, 0), Qt::Unchecked, Qt::CheckStateRole);
    if (!verify(!difference->visible() && all->checkState() == Qt::PartiallyChecked, "Hide one difference"))
        return 1;
    all->click();
    if (!verify(difference->visible() && all->checkState() == Qt::Checked, "Show all includes differences"))
        return 1;
    model->setData(model->index(0, 0), Qt::Unchecked, Qt::CheckStateRole);
    if (!verify(difference->visible(), "Hiding a source leaves the difference visible"))
        return 1;
    key(*table, Qt::Key_Escape);
    selectRow(0);
    key(*table, Qt::Key_Delete);
    if (!verify(model->rowCount() == 1 && plot->graphCount() == 1, "Removing a source removes its differences"))
        return 1;

    const auto clickHeader = [&](int column) {
        auto *header = table->horizontalHeader();
        click(header->viewport(), {header->sectionViewportPosition(column) + header->sectionSize(column) / 2,
                                   header->height() / 2});
    };
    const auto other = temp.filePath("first/a.s2p");
    if (!QFile::copy(files.at(0), other))
        return 1;
    if (!verify(dropFiles(window.cascadeTableView()->viewport(), {QUrl::fromLocalFile(other)}),
                "Open a Touchstone file dropped on the cascade table"))
        return 1;
    clickHeader(2);
    if (!verify(model->index(0, 2).data().toString() == "a.s2p", "File header sorts ascending"))
        return 1;
    clickHeader(2);
    if (!verify(model->index(0, 2).data().toString() == "same.S2P", "Repeated File click sorts descending"))
        return 1;

    window.findChild<QCheckBox *>("checkBoxS21")->setChecked(true);
    app.processEvents();
    click(table->viewport(), table->visualRect(model->index(0, 2)).center());
    click(table->viewport(), table->visualRect(model->index(1, 2)).center(), Qt::ControlModifier);
    clickHeader(3);
    if (!verify(model->index(0, 3).data().toString() == "first" &&
                selection->selectedRows().size() == 2, "Folder sort keeps file selection"))
        return 1;
    table->setFocus();
    key(*table, Qt::Key_Minus);
    QSet<QString> parameters;
    for (int i = 0; i < plot->graphCount(); ++i) {
        const auto *graph = plot->graph(i);
        if (!graph->property("math_plot").toBool())
            continue;
        if (!verify(std::abs(graph->data()->constBegin()->value - 20 * std::log10(2)) < 1e-6,
                    "Sorting preserves subtraction order after mouse selection"))
            return 1;
        parameters.insert(graph->property("math_plot_source_meta").toList().first().toMap().value("sparam_key").toString());
    }
    if (!verify(model->rowCount() == 4 && parameters == QSet<QString>{"s11", "s21"},
                "File selection creates a difference for every plotted parameter"))
        return 1;
    clickHeader(3);
    if (!verify(model->index(0, 3).data().toString() == "second", "Repeated Folder click sorts descending"))
        return 1;
    std::cout << "File list tests passed.\n";
}
