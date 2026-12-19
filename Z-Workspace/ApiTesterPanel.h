#pragma once

#include <QElapsedTimer>
#include <QWidget>

class QComboBox;
class CodeEditor;
class QLabel;
class QLineEdit;
class QJsonValue;
class QNetworkAccessManager;
class QNetworkReply;
class QPlainTextEdit;
class QPushButton;
class QStackedWidget;
class QTableWidget;
class QTabWidget;
class QTimer;
class QTreeWidget;
class QTreeWidgetItem;

// Local-first HTTP workbench for testing REST endpoints during development.
class ApiTesterPanel final : public QWidget {
    Q_OBJECT
public:
    explicit ApiTesterPanel(QWidget* parent = nullptr);
    ~ApiTesterPanel() override;

private:
    void buildUi();
    QWidget* buildKeyValueTab(const QString& title, QTableWidget*& table);
    void addKeyValueRow(QTableWidget* table, const QString& key = {}, const QString& value = {});
    void sendRequest();
    void finishRequest(QNetworkReply* reply);
    void cancelRequest();
    void addHistoryEntry(const QString& method, const QString& url);
    void loadHistory(int index);
    void loadFastApiPreset();
    void loadExpressPreset();
    void formatRequestJson();
    void validateRequestJson();
    void populateJsonTree(const QJsonValue& value);
    void addJsonTreeValue(QTreeWidgetItem* parent, const QString& key, const QJsonValue& value, int depth, int& count);
    void setBusy(bool busy);

    QNetworkAccessManager* m_network = nullptr;
    QNetworkReply* m_reply = nullptr;
    QTimer* m_timeout = nullptr;
    QElapsedTimer m_elapsed;

    QComboBox* m_method = nullptr;
    QLineEdit* m_url = nullptr;
    QComboBox* m_history = nullptr;
    QPushButton* m_send = nullptr;
    QPushButton* m_cancel = nullptr;
    QTableWidget* m_params = nullptr;
    QTableWidget* m_headers = nullptr;
    QTableWidget* m_responseHeaders = nullptr;
    QComboBox* m_authType = nullptr;
    QStackedWidget* m_authPages = nullptr;
    QLineEdit* m_bearerToken = nullptr;
    QLineEdit* m_basicUser = nullptr;
    QLineEdit* m_basicPassword = nullptr;
    QLineEdit* m_apiKeyName = nullptr;
    QLineEdit* m_apiKeyValue = nullptr;
    QComboBox* m_apiKeyLocation = nullptr;
    QComboBox* m_bodyType = nullptr;
    CodeEditor* m_body = nullptr;
    CodeEditor* m_response = nullptr;
    QPlainTextEdit* m_rawResponse = nullptr;
    QTreeWidget* m_jsonTree = nullptr;
    QTabWidget* m_responseTabs = nullptr;
    QLabel* m_resultLabel = nullptr;
    QLabel* m_durationLabel = nullptr;
    bool m_cancelled = false;
    bool m_timedOut = false;
};
