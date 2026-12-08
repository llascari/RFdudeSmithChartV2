#pragma once

#include "RfModel.h"

#include <QMainWindow>
#include <QImage>
#include <functional>

class QLabel;
class QTableWidget;
class SmithChartWidget;
class SchematicWidget;
class FrequencyResponseDialog;
class QAction;
class QDockWidget;
class QNetworkAccessManager;
class QNetworkReply;

class MainWindow final : public QMainWindow
{
    Q_OBJECT

public:
    explicit MainWindow(QWidget* parent = nullptr);
    const rf::Document& document() const { return document_; }
    bool openDocument(const QString& path);
    bool saveDocument(const QString& path);
    bool isModified() const;
    QImage chartImage();
    bool importTouchstone(const QString& path);
    bool importReferenceOverlay(const QString& path);
    // Docks the frequency response beside the Smith chart (widening the window if needed).
    void showResponsePanel();

protected:
    void closeEvent(QCloseEvent* event) override;
    bool eventFilter(QObject* watched, QEvent* event) override;

private:
    void buildActions();
    void refresh();
    bool change(const std::function<void(rf::Document&)>& mutation);

    /// @brief Adds a component using the default connection for its type.
    /// @param kind Component type. The editor opens so the user can set its values.
    void addComponent(rf::Kind kind);

    /// @brief Adds a component with a given connection, for example from a palette button.
    /// @details The editor opens with this connection selected; the user can still change
    /// it there. Nothing is added if the editor is cancelled.
    /// @param kind Component type.
    /// @param connection How the component is connected.
    void addComponent(rf::Kind kind, rf::Connection connection);
    void editSelected();
    void deleteSelected();
    void cutSelected();
    void copySelected();
    void pasteComponent();
    void insertComponentRight();
    std::optional<rf::Component> readClipboardComponent();
    void writeClipboardComponent(const rf::Component& component);
    void select(int index);
    void tune(int direction, Qt::KeyboardModifiers modifiers = Qt::NoModifier);
    void settings(const QString& focus = {});
    void undo();
    void redo();
    void newDocument();
    void chooseOpen();
    void chooseExample();
    bool chooseSave(bool saveAs = false);
    bool confirmDiscard();
    void inspectImpedance(double real, double imaginary, QPoint position);
    void exportChart();
    void exportLtspice();

    void exportQucs();
    void copyQucs();
    void showQucsNotes(const std::vector<std::string>& warnings);

    void showFrequencyResponse();
    /// @brief Stores the current network as a memory; its S11 stays on the response plot.
    void memorizeNetwork();
    /// @brief Restores the network of memory @p index into the live document (undoable).
    void recallMemory(int index);
    void chooseTouchstone();
    void chooseReferenceOverlay();
    void clearReferenceOverlay();
    void ensureFrequencyResponse();
    void checkForUpdates();

    rf::Document document_;
    rf::Document saved_;
    rf::Evaluation evaluation_;
    std::vector<rf::Document> undo_;
    std::vector<rf::Document> redo_;
    QString path_;
    bool imported_ = false;
    SmithChartWidget* chart_;
    SchematicWidget* schematic_;
    FrequencyResponseDialog* response_ = nullptr;
    QDockWidget* responseDock_ = nullptr;
    bool twoPortResponse_ = false;  // set by the filter wizard; applied when the panel is created
    QTableWidget* table_;
    QLabel* summary_;
    QLabel* metrics_;
    QAction* undoAction_ = nullptr;
    QAction* redoAction_ = nullptr;
    QAction* editAction_ = nullptr;
    QAction* deleteAction_ = nullptr;
    QAction* cutAction_ = nullptr;
    QAction* copyAction_ = nullptr;
    QAction* pasteAction_ = nullptr;
    QAction* insertAction_ = nullptr;
    std::optional<rf::Component> clipboardComponent_;
    QString clipboardPlainText_;
    QAction* referenceOverlayAction_ = nullptr;
    QAction* stabilitySourceCircleAction_ = nullptr;
    QAction* stabilityLoadCircleAction_ = nullptr;
    QAction* stabilityUnstableShadeAction_ = nullptr;
    QAction* s11TrajectoryAction_ = nullptr;
    QAction* s22TrajectoryAction_ = nullptr;
    QAction* simpleTrajectoriesAction_ = nullptr;
    std::vector<QAction*> displayActions_;
    QNetworkAccessManager* updateNetwork_ = nullptr;
};
