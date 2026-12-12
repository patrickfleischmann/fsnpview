#include <QApplication>
#include <QCoreApplication>
#include <QTableView>
#include <QWheelEvent>
#include <QStandardItemModel>
#include <QLineEdit>
#include <QComboBox>
#include <QCheckBox>
#include <QFontMetrics>
#include <QHeaderView>
#include <QPushButton>
#include <QTimer>
#include "qcustomplot.h"
#include <cmath>
#include <QRect>
#include <QEventLoop>

#include "mainwindow.h"
#include "networkcascade.h"
#include "networklumped.h"
#include "plotsettingsdialog.h"

#include <algorithm>
#include <iostream>

namespace {
constexpr int ColumnTo = 3;
constexpr int ColumnFrom = 4;
constexpr int ColumnFirstParameterValue = 6;

bool sendWheelEvent(QTableView *view, const QModelIndex &index, int angleDeltaY)
{
    if (!view || !index.isValid())
        return false;

    QRect rect = view->visualRect(index);
    if (!rect.isValid())
        return false;

    QPoint localPos = rect.center();
    QPoint globalPos = view->viewport()->mapToGlobal(localPos);

    QWheelEvent event(localPos, globalPos, QPoint(), QPoint(0, angleDeltaY),
                      Qt::NoButton, Qt::NoModifier, Qt::ScrollUpdate, false);
    return QCoreApplication::sendEvent(view->viewport(), &event);
}
}

int main(int argc, char **argv)
{
    qputenv("QT_QPA_PLATFORM", QByteArray("offscreen"));
    QApplication app(argc, argv);

    MainWindow window;
    window.show();
    QApplication::processEvents(QEventLoop::AllEvents);

    auto *lumpedView = window.findChild<QTableView *>("tableViewNetworkLumped");
    auto *cascadeView = window.cascadeTableView();
    if (!lumpedView || !cascadeView || !lumpedView->isColumnHidden(ColumnTo)
            || !lumpedView->isColumnHidden(ColumnFrom) || cascadeView->isColumnHidden(ColumnTo)
            || cascadeView->isColumnHidden(ColumnFrom)) {
        std::cerr << "Port columns should be visible only in the cascade\n";
        return 1;
    }
    for (auto *view : {lumpedView, cascadeView}) {
        QFont valueFont = view->font();
        valueFont.setBold(true);
        const QFontMetrics metrics(valueFont);
        for (int column = ColumnFirstParameterValue; column < view->model()->columnCount(); column += 2) {
            const int width = view->columnWidth(column);
            if (view->horizontalHeader()->sectionResizeMode(column) != QHeaderView::Fixed
                    || width < metrics.horizontalAdvance(QStringLiteral("000000000"))
                    || width >= metrics.horizontalAdvance(QStringLiteral("000000000000"))) {
                std::cerr << "Value columns should fit nine characters with padding\n";
                return 1;
            }
        }
    }
    if (lumpedView->model()->index(0, ColumnFirstParameterValue).data().toString() != QStringLiteral("50"))
        return 1;

    auto *lumpedAll = lumpedView->findChild<QCheckBox *>("lumpedVisibilityCheckbox");
    auto *cascadeAll = cascadeView->findChild<QCheckBox *>("cascadeVisibilityCheckbox");
    auto *plot = window.findChild<QCustomPlot *>("widgetGraph");
    if (!lumpedAll || !cascadeAll || !plot || !lumpedAll->isEnabled() ||
            lumpedAll->checkState() != Qt::Unchecked || cascadeAll->isEnabled()) {
        std::cerr << "Unexpected visibility header states at startup\n";
        return 1;
    }
    auto *lumpedModel = lumpedView->model();
    lumpedModel->setData(lumpedModel->index(0, 0), Qt::Checked, Qt::CheckStateRole);
    if (lumpedAll->checkState() != Qt::PartiallyChecked || plot->graphCount() != 1) {
        std::cerr << "A single visible lumped element should produce a mixed header state\n";
        return 1;
    }
    lumpedAll->click();
    if (lumpedAll->checkState() != Qt::Checked || plot->graphCount() != lumpedModel->rowCount()) {
        std::cerr << "The lumped header should show all lumped element traces\n";
        return 1;
    }

    auto *firstStage = new NetworkLumped(NetworkLumped::NetworkType::R_series, {50.0});
    auto *secondStage = new NetworkLumped(NetworkLumped::NetworkType::R_shunt, {50.0});
    secondStage->setActive(false);
    window.addNetworkToCascade(firstStage);
    window.addNetworkToCascade(secondStage);
    if (!cascadeAll->isEnabled() || cascadeAll->checkState() != Qt::PartiallyChecked) {
        std::cerr << "The cascade header should reflect active and inactive stages\n";
        return 1;
    }
    cascadeAll->click();
    if (cascadeAll->checkState() != Qt::Checked || !firstStage->isActive() || !secondStage->isActive() ||
            plot->graphCount() != lumpedModel->rowCount() + 1) {
        std::cerr << "The cascade header should enable every stage and show the cascade trace\n";
        return 1;
    }
    lumpedAll->click();
    if (lumpedAll->checkState() != Qt::Unchecked || plot->graphCount() != 1) {
        std::cerr << "Hiding lumped element traces should leave the cascade trace visible\n";
        return 1;
    }
    cascadeAll->click();
    if (cascadeAll->checkState() != Qt::Unchecked || firstStage->isActive() || secondStage->isActive() ||
            plot->graphCount() != 0) {
        std::cerr << "Hiding the cascade trace should disable every stage\n";
        return 1;
    }
    lumpedAll->click();
    if (lumpedAll->checkState() != Qt::PartiallyChecked || plot->graphCount() != 1 ||
            lumpedModel->index(0, 0).data(Qt::CheckStateRole).toInt() != Qt::Checked) {
        std::cerr << "The lumped header should restore the previously checked rows\n";
        return 1;
    }
    cascadeAll->click();
    if (cascadeAll->checkState() != Qt::PartiallyChecked || !firstStage->isActive() ||
            secondStage->isActive() || plot->graphCount() != 2) {
        std::cerr << "The cascade header should restore the previously active stages\n";
        return 1;
    }
    window.clearCascade();
    if (cascadeAll->isEnabled()) {
        std::cerr << "The cascade header should be disabled with no stages\n";
        return 1;
    }
    lumpedAll->click();
    lumpedAll->click();

    auto *autoscale = window.findChild<QPushButton *>("pushButtonAutoscale");
    auto *settings = window.findChild<QPushButton *>("pushButtonSettings");
    if (!autoscale || !settings || settings->parentWidget() != autoscale->parentWidget()
            || settings->x() <= autoscale->geometry().right())
        return 1;
    bool settingsOpened = false;
    QTimer::singleShot(0, &window, [&settingsOpened] {
        auto *modal = QApplication::activeModalWidget();
        settingsOpened = qobject_cast<PlotSettingsDialog *>(modal) != nullptr;
        if (modal)
            modal->close();
    });
    settings->click();
    QApplication::processEvents();
    if (!settingsOpened) {
        std::cerr << "Settings should open the Plot Settings dialog\n";
        return 1;
    }

    auto *windowType = window.findChild<QComboBox*>("comboBoxTdrWindow");
    if (!windowType || windowType->currentText() != "Hann"
            || windowType->itemText(0) != "Square"
            || window.findChild<QLineEdit*>("lineEditRiseTime")
            || window.findChild<QWidget*>("labelRiseTime"))
        return 1;
    if (windowType->sizePolicy().horizontalPolicy() != QSizePolicy::Fixed)
        return 1;
    for (const auto *name : {"lineEditGateStart", "lineEditGateStop", "lineEditEpsilonR"}) {
        auto *edit = window.findChild<QLineEdit*>(name);
        if (!edit || edit->minimumWidth() != edit->maximumWidth()
                || edit->width() >= edit->sizeHint().width())
            return 1;
    }
    windowType->setCurrentIndex(2);
    if (Network::timeGateSettings().window != TDRCalculator::WindowType::Blackman)
        return 1;

    auto *gateMarkers = window.findChild<QCheckBox*>("checkBoxGateMarkers");
    auto *tdr = window.findChild<QCheckBox*>("checkBoxTDR");
    auto *startLine = plot ? plot->findChild<QCPItemStraightLine*>("gateStartLine") : nullptr;
    auto *stopLine = plot ? plot->findChild<QCPItemStraightLine*>("gateStopLine") : nullptr;
    if (!gateMarkers || !tdr || !startLine || !stopLine || startLine->visible())
        return 1;
    gateMarkers->setChecked(true);
    if (startLine->visible()) // Frequency plots must not show distance markers.
        return 1;
    tdr->setChecked(true);
    plot->xAxis->setRange(0, 2);
    plot->replot();
    if (!startLine->visible() || !stopLine->visible()
            || startLine->pen().style() != Qt::DashLine)
        return 1;
    const auto dragLine = [&](QCPItemStraightLine *line, double target) {
        const QPointF from(line->point1->pixelPosition().x(), plot->axisRect()->rect().center().y());
        const QPointF to(plot->xAxis->coordToPixel(target), from.y());
        QMouseEvent press(QEvent::MouseButtonPress, from, from, Qt::LeftButton, Qt::LeftButton, Qt::NoModifier);
        QCoreApplication::sendEvent(plot, &press);
        QMouseEvent move(QEvent::MouseMove, to, to, Qt::NoButton, Qt::LeftButton, Qt::NoModifier);
        QCoreApplication::sendEvent(plot, &move);
        QMouseEvent release(QEvent::MouseButtonRelease, to, to, Qt::LeftButton, Qt::NoButton, Qt::NoModifier);
        QCoreApplication::sendEvent(plot, &release);
    };
    dragLine(stopLine, 1.5);
    if (std::abs(Network::timeGateSettings().stopDistance - 1.5) > 0.02)
        return 1;
    dragLine(startLine, 0.5);
    if (std::abs(Network::timeGateSettings().startDistance - 0.5) > 0.02
            || plot->selectionRectMode() != QCP::srmZoom)
        return 1;
    auto *startEdit = window.findChild<QLineEdit*>("lineEditGateStart");
    if (!startEdit || std::abs(startEdit->text().toDouble() - 0.5) > 0.02)
        return 1;
    startEdit->setText("0.25");
    QMetaObject::invokeMethod(startEdit, "editingFinished", Qt::DirectConnection);
    if (std::abs(startLine->point1->key() - 0.25) > 1e-10)
        return 1;
    dragLine(startLine, 1.9);
    if (Network::timeGateSettings().startDistance > Network::timeGateSettings().stopDistance)
        return 1;
    gateMarkers->setChecked(false);
    if (startLine->visible() || stopLine->visible())
        return 1;
    tdr->setChecked(false);

    auto *cascade = window.cascade();
    if (!cascade) {
        std::cerr << "Cascade is not available" << std::endl;
        return 1;
    }

    auto *network = new NetworkLumped(NetworkLumped::NetworkType::R_series, {50.0});
    window.addNetworkToCascade(network);
    QApplication::processEvents();

    auto *model = qobject_cast<QStandardItemModel*>(cascadeView->model());
    if (!model) {
        std::cerr << "Unexpected cascade model type" << std::endl;
        return 1;
    }

    if (model->rowCount() == 0) {
        std::cerr << "Cascade model has no rows" << std::endl;
        return 1;
    }
    if (model->index(0, ColumnFirstParameterValue).data().toString() != QStringLiteral("50")) {
        std::cerr << "Cascade values should display without leading spaces\n";
        return 1;
    }

    if (QLineEdit *multiplier = window.findChild<QLineEdit*>("lineEditMouseWheelMult")) {
        multiplier->setText(QStringLiteral("10"));
    }

    const QModelIndex toIndex = model->index(0, ColumnTo);
    const QModelIndex fromIndex = model->index(0, ColumnFrom);

    cascadeView->scrollTo(toIndex);
    QApplication::processEvents();

    int initialTo = model->data(toIndex).toInt();
    int initialFrom = model->data(fromIndex).toInt();
    int portCount = cascade->getNetworks().isEmpty() ? 0 : cascade->getNetworks().first()->portCount();

    if (portCount <= 0) {
        std::cerr << "Invalid port count" << std::endl;
        return 1;
    }

    if (!sendWheelEvent(cascadeView, toIndex, -120)) {
        std::cerr << "Failed to send wheel event to 'To' column" << std::endl;
        return 1;
    }
    QApplication::processEvents();

    int decreasedTo = model->data(toIndex).toInt();
    int expectedDecrease = std::max(1, initialTo - 1);
    if (decreasedTo != expectedDecrease || cascade->toPort(0) != expectedDecrease) {
        std::cerr << "Unexpected 'To' value after decrement: " << decreasedTo << std::endl;
        return 1;
    }

    if (initialTo > 1 && decreasedTo - initialTo != -1) {
        std::cerr << "'To' column did not change by exactly one step" << std::endl;
        return 1;
    }

    if (!sendWheelEvent(cascadeView, toIndex, -120)) {
        std::cerr << "Failed to send wheel event to 'To' column for clamp" << std::endl;
        return 1;
    }
    QApplication::processEvents();

    int clampedTo = model->data(toIndex).toInt();
    if (clampedTo != 1 || cascade->toPort(0) != 1) {
        std::cerr << "'To' column should clamp at 1" << std::endl;
        return 1;
    }

    if (!sendWheelEvent(cascadeView, fromIndex, 120)) {
        std::cerr << "Failed to send wheel event to 'From' column" << std::endl;
        return 1;
    }
    QApplication::processEvents();

    int increasedFrom = model->data(fromIndex).toInt();
    int expectedIncrease = std::min(portCount, initialFrom + 1);
    if (increasedFrom != expectedIncrease || cascade->fromPort(0) != expectedIncrease) {
        std::cerr << "Unexpected 'From' value after increment: " << increasedFrom << std::endl;
        return 1;
    }

    if (initialFrom < portCount && increasedFrom - initialFrom != 1) {
        std::cerr << "'From' column did not change by exactly one step" << std::endl;
        return 1;
    }

    if (!sendWheelEvent(cascadeView, fromIndex, 120)) {
        std::cerr << "Failed to send wheel event to 'From' column for clamp" << std::endl;
        return 1;
    }
    QApplication::processEvents();

    int clampedFrom = model->data(fromIndex).toInt();
    if (clampedFrom != portCount || cascade->fromPort(0) != portCount) {
        std::cerr << "'From' column should clamp at port count" << std::endl;
        return 1;
    }

    return 0;
}
