#pragma once

#include <QDialog>

class CodeEditor;
class QLabel;
class QTimer;
class QCloseEvent;

// Syntax-aware neon code editor for local text and source files, with auto-save.
class FileReaderDialog : public QDialog {
    Q_OBJECT
public:
    explicit FileReaderDialog(const QString& path, QWidget* parent = nullptr);
    static bool canReadAsText(const QString& path);

public slots:
    void reject() override;

protected:
    void paintEvent(QPaintEvent* event) override;
    void closeEvent(QCloseEvent* event) override;

private:
    bool save();
    bool saveAs();
    bool writeFile(bool quiet);
    void autoSave();
    void refreshHeader();
    void setStatus(const QString& text, const QString& color);
    int scanY() const;

    CodeEditor* m_editor = nullptr;
    QLabel* m_title = nullptr;
    QLabel* m_status = nullptr;
    QLabel* m_zoom = nullptr;
    QTimer* m_animation = nullptr;
    QTimer* m_autosave = nullptr;
    QString m_path;
    qreal m_phase = 0;
};
