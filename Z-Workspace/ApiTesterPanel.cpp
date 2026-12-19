#include "ApiTesterPanel.h"

#include "CodeEditor.h"
#include "Widgets.h"

#include <QAbstractItemView>
#include <QClipboard>
#include <QComboBox>
#include <QFormLayout>
#include <QGuiApplication>
#include <QHeaderView>
#include <QHBoxLayout>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QJsonParseError>
#include <QLabel>
#include <QLineEdit>
#include <QNetworkAccessManager>
#include <QNetworkReply>
#include <QNetworkRequest>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QRegularExpression>
#include <QSettings>
#include <QSignalBlocker>
#include <QStackedWidget>
#include <QTableWidget>
#include <QTableWidgetItem>
#include <QTabWidget>
#include <QTimer>
#include <QTreeWidget>
#include <QTreeWidgetItem>
#include <QUrl>
#include <QUrlQuery>
#include <QVBoxLayout>

namespace {
QTableWidget* makeKeyValueTable(QWidget* parent) {
    auto* table = new QTableWidget(0, 3, parent);
    table->setHorizontalHeaderLabels({"ON", "KEY", "VALUE"});
    table->horizontalHeader()->setSectionResizeMode(0, QHeaderView::ResizeToContents);
    table->horizontalHeader()->setSectionResizeMode(1, QHeaderView::ResizeToContents);
    table->horizontalHeader()->setSectionResizeMode(2, QHeaderView::Stretch);
    table->verticalHeader()->setVisible(false);
    table->setSelectionBehavior(QAbstractItemView::SelectRows);
    table->setAlternatingRowColors(true);
    table->setMinimumHeight(130);
    return table;
}

QString jsonValueText(const QJsonValue& value) {
    if (value.isString()) return value.toString();
    if (value.isBool()) return value.toBool() ? "true" : "false";
    if (value.isNull()) return "null";
    if (value.isDouble()) return QString::number(value.toDouble(), 'g', 15);
    if (value.isObject()) return "{…}";
    if (value.isArray()) return "[… ]";
    return {};
}

QString jsonType(const QJsonValue& value) {
    if (value.isObject()) return "Object";
    if (value.isArray()) return QString("Array (%1)").arg(value.toArray().size());
    if (value.isString()) return "String";
    if (value.isDouble()) return "Number";
    if (value.isBool()) return "Boolean";
    if (value.isNull()) return "Null";
    return "Value";
}

QJsonDocument parseJson(const QString& text, QJsonParseError* error) {
    return QJsonDocument::fromJson(text.toUtf8(), error);
}
}

ApiTesterPanel::ApiTesterPanel(QWidget* parent) : QWidget(parent), m_network(new QNetworkAccessManager(this)) {
    buildUi();
    m_timeout = new QTimer(this);
    m_timeout->setSingleShot(true);
    m_timeout->setInterval(30000);
    connect(m_timeout, &QTimer::timeout, this, [this] {
        if (!m_reply) return;
        m_timedOut = true;
        m_reply->abort();
    });

    QSettings settings;
    const QStringList saved = settings.value("ApiTester/history").toStringList();
    for (const QString& entry : saved) {
        const QJsonObject object = QJsonDocument::fromJson(entry.toUtf8()).object();
        const QString method = object.value("method").toString();
        const QString url = object.value("url").toString();
        if (method.isEmpty() || url.isEmpty()) continue;
        const QString display = method + "  " + url;
        m_history->addItem(display, entry);
    }
    m_history->setCurrentIndex(0);
}

ApiTesterPanel::~ApiTesterPanel() {
    if (m_reply) m_reply->abort();
}

void ApiTesterPanel::buildUi() {
    auto* root = new QVBoxLayout(this);
    root->setContentsMargins(4, 4, 4, 4);
    root->setSpacing(8);

    auto* heading = new QHBoxLayout;
    auto* title = new QLabel("HTTP WORKBENCH", this);
    title->setStyleSheet("color:#00f0ff; font-size:16px; font-weight:700; letter-spacing:2px;");
    auto* hint = new QLabel("REST client  //  local-first development testing", this);
    hint->setStyleSheet("color:#7396a7;");
    auto* fastApi = new NeonButton("FASTAPI :8000", this);
    auto* express = new NeonButton("EXPRESS :3000", this);
    heading->addWidget(title);
    heading->addSpacing(10);
    heading->addWidget(hint, 1);
    heading->addWidget(fastApi);
    heading->addWidget(express);
    root->addLayout(heading);

    auto* requestBar = new QHBoxLayout;
    m_method = new QComboBox(this);
    m_method->addItems({"GET", "HEAD", "POST", "PUT", "PATCH", "DELETE", "OPTIONS", "TRACE", "CONNECT"});
    // Keep the standard REST verbs in the dropdown while allowing custom HTTP
    // methods to be typed directly into the selector.
    m_method->setEditable(true);
    m_method->setInsertPolicy(QComboBox::NoInsert);
    m_method->setMaxVisibleItems(9);
    m_method->setMinimumWidth(126);
    m_method->setMinimumHeight(38);
    m_method->setObjectName("httpMethodSelector");
    m_method->setToolTip("Choose an HTTP method, or type a custom method.");
    m_method->setCurrentText("GET");
    m_url = new QLineEdit(this);
    m_url->setPlaceholderText("http://127.0.0.1:8000/items  or  https://api.example.com/v1/health");
    m_history = new QComboBox(this);
    m_history->setMinimumWidth(220);
    m_history->addItem("RECENT REQUESTS");
    m_send = new NeonButton("SEND  ▶", this);
    m_send->setMinimumWidth(104);
    m_cancel = new NeonButton("CANCEL", this, true);
    m_cancel->setEnabled(false);
    requestBar->addWidget(m_method);
    requestBar->addWidget(m_url, 1);
    requestBar->addWidget(m_history);
    requestBar->addWidget(m_send);
    requestBar->addWidget(m_cancel);
    root->addLayout(requestBar);

    auto* requestTabs = new QTabWidget(this);
    QTableWidget* params = nullptr;
    QTableWidget* headers = nullptr;
    requestTabs->addTab(buildKeyValueTab("", params), "PARAMS");
    requestTabs->addTab(buildKeyValueTab("", headers), "HEADERS");
    m_params = params;
    m_headers = headers;

    auto* authPage = new QWidget(requestTabs);
    auto* authLayout = new QVBoxLayout(authPage);
    authLayout->setContentsMargins(10, 10, 10, 10);
    auto* authTop = new QHBoxLayout;
    authTop->addWidget(new QLabel("AUTHORIZATION", authPage));
    m_authType = new QComboBox(authPage);
    m_authType->addItems({"No Auth", "Bearer Token", "Basic Auth", "API Key"});
    m_authType->setMaximumWidth(190);
    authTop->addWidget(m_authType);
    authTop->addStretch();
    authLayout->addLayout(authTop);
    m_authPages = new QStackedWidget(authPage);
    m_authPages->addWidget(new QWidget(m_authPages));

    auto* bearerPage = new QWidget(m_authPages);
    auto* bearerLayout = new QFormLayout(bearerPage);
    m_bearerToken = new QLineEdit(bearerPage);
    m_bearerToken->setEchoMode(QLineEdit::Password);
    m_bearerToken->setPlaceholderText("Paste access token");
    bearerLayout->addRow("Token", m_bearerToken);
    m_authPages->addWidget(bearerPage);

    auto* basicPage = new QWidget(m_authPages);
    auto* basicLayout = new QFormLayout(basicPage);
    m_basicUser = new QLineEdit(basicPage);
    m_basicPassword = new QLineEdit(basicPage);
    m_basicPassword->setEchoMode(QLineEdit::Password);
    basicLayout->addRow("Username", m_basicUser);
    basicLayout->addRow("Password", m_basicPassword);
    m_authPages->addWidget(basicPage);

    auto* apiKeyPage = new QWidget(m_authPages);
    auto* apiKeyLayout = new QFormLayout(apiKeyPage);
    m_apiKeyName = new QLineEdit("X-API-Key", apiKeyPage);
    m_apiKeyValue = new QLineEdit(apiKeyPage);
    m_apiKeyValue->setEchoMode(QLineEdit::Password);
    m_apiKeyLocation = new QComboBox(apiKeyPage);
    m_apiKeyLocation->addItems({"Header", "Query parameter"});
    apiKeyLayout->addRow("Key name", m_apiKeyName);
    apiKeyLayout->addRow("Key value", m_apiKeyValue);
    apiKeyLayout->addRow("Add to", m_apiKeyLocation);
    m_authPages->addWidget(apiKeyPage);
    authLayout->addWidget(m_authPages, 1);
    requestTabs->addTab(authPage, "AUTH");

    auto* bodyPage = new QWidget(requestTabs);
    auto* bodyLayout = new QVBoxLayout(bodyPage);
    bodyLayout->setContentsMargins(8, 8, 8, 8);
    auto* bodyToolbar = new QHBoxLayout;
    m_bodyType = new QComboBox(bodyPage);
    m_bodyType->addItems({"JSON", "Text", "No Body"});
    auto* format = new NeonButton("FORMAT JSON", bodyPage);
    auto* validate = new NeonButton("VALIDATE", bodyPage);
    bodyToolbar->addWidget(new QLabel("BODY TYPE", bodyPage));
    bodyToolbar->addWidget(m_bodyType);
    bodyToolbar->addStretch();
    bodyToolbar->addWidget(format);
    bodyToolbar->addWidget(validate);
    bodyLayout->addLayout(bodyToolbar);
    m_body = new CodeEditor(bodyPage);
    m_body->configureForSuffix("json");
    m_body->setPlainText("{\n  \n}");
    bodyLayout->addWidget(m_body, 1);
    requestTabs->addTab(bodyPage, "BODY");

    root->addWidget(requestTabs, 3);

    auto* responseHeader = new QHBoxLayout;
    auto* responseTitle = new QLabel("RESPONSE", this);
    responseTitle->setStyleSheet("color:#00f0ff; font-weight:700; letter-spacing:1px;");
    m_resultLabel = new QLabel("READY  •  Send a request to inspect the response", this);
    m_resultLabel->setStyleSheet("color:#a8ff60;");
    m_durationLabel = new QLabel("—", this);
    m_durationLabel->setStyleSheet("color:#82b8c8;");
    auto* copyResponse = new NeonButton("COPY BODY", this);
    responseHeader->addWidget(responseTitle);
    responseHeader->addSpacing(12);
    responseHeader->addWidget(m_resultLabel, 1);
    responseHeader->addWidget(m_durationLabel);
    responseHeader->addWidget(copyResponse);
    root->addLayout(responseHeader);

    m_responseTabs = new QTabWidget(this);
    m_response = new CodeEditor(m_responseTabs);
    m_response->configureForSuffix("json");
    m_response->setReadOnly(true);
    m_response->setPlaceholderText("Pretty JSON response appears here. Non-JSON responses are shown as text.");
    m_rawResponse = new QPlainTextEdit(m_responseTabs);
    m_rawResponse->setReadOnly(true);
    m_rawResponse->setPlaceholderText("Raw response body");
    m_jsonTree = new QTreeWidget(m_responseTabs);
    m_jsonTree->setHeaderLabels({"JSON PATH", "VALUE / TYPE"});
    m_jsonTree->header()->setSectionResizeMode(0, QHeaderView::ResizeToContents);
    m_jsonTree->header()->setSectionResizeMode(1, QHeaderView::Stretch);
    m_responseTabs->addTab(m_response, "PRETTY");
    m_responseTabs->addTab(m_rawResponse, "RAW");
    m_responseTabs->addTab(m_jsonTree, "JSON TREE");

    auto* responseHeadersPage = new QWidget(m_responseTabs);
    auto* responseHeadersLayout = new QVBoxLayout(responseHeadersPage);
    responseHeadersLayout->setContentsMargins(4, 4, 4, 4);
    m_responseHeaders = new QTableWidget(0, 2, responseHeadersPage);
    m_responseHeaders->setHorizontalHeaderLabels({"HEADER", "VALUE"});
    m_responseHeaders->horizontalHeader()->setSectionResizeMode(0, QHeaderView::ResizeToContents);
    m_responseHeaders->horizontalHeader()->setSectionResizeMode(1, QHeaderView::Stretch);
    m_responseHeaders->verticalHeader()->setVisible(false);
    responseHeadersLayout->addWidget(m_responseHeaders);
    m_responseTabs->addTab(responseHeadersPage, "RESPONSE HEADERS");
    root->addWidget(m_responseTabs, 2);

    setStyleSheet(
        "QWidget { color:#d8fbff; }"
        "QLineEdit, QComboBox, QPlainTextEdit, QTableWidget, QTreeWidget { background:#020714; color:#d8fbff; border:1px solid rgba(0,240,255,90); padding:5px; selection-background-color:rgba(0,240,255,65); }"
        "QComboBox#httpMethodSelector { color:#a8ff60; font-weight:700; padding-right:24px; }"
        "QComboBox#httpMethodSelector::drop-down { width:24px; border-left:1px solid rgba(0,240,255,110); }"
        "QTabWidget::pane { border:1px solid rgba(0,240,255,75); background:#050b18; }"
        "QTabBar::tab { background:#091426; color:#82b8c8; padding:7px 13px; border:1px solid #112a3e; }"
        "QTabBar::tab:selected { background:#102237; color:#00f0ff; border-bottom:2px solid #00f0ff; }"
        "QHeaderView::section { background:#101a2b; color:#90c5d3; border:0; padding:6px; }"
        "QTableWidget { alternate-background-color:#07101e; gridline-color:#17263a; }"
        "QComboBox QAbstractItemView { background:#07101e; color:#d8fbff; selection-background-color:#12334a; }"
        "QPushButton { color:#eaffff; background:rgba(0,240,255,32); border:1px solid rgba(0,240,255,120); padding:6px 10px; }"
        "QPushButton:hover { background:rgba(0,240,255,80); }"
    );

    connect(m_send, &QPushButton::clicked, this, &ApiTesterPanel::sendRequest);
    connect(m_cancel, &QPushButton::clicked, this, &ApiTesterPanel::cancelRequest);
    connect(m_url, &QLineEdit::returnPressed, this, &ApiTesterPanel::sendRequest);
    connect(m_history, QOverload<int>::of(&QComboBox::currentIndexChanged), this, &ApiTesterPanel::loadHistory);
    connect(m_authType, QOverload<int>::of(&QComboBox::currentIndexChanged), m_authPages, &QStackedWidget::setCurrentIndex);
    connect(fastApi, &QPushButton::clicked, this, &ApiTesterPanel::loadFastApiPreset);
    connect(express, &QPushButton::clicked, this, &ApiTesterPanel::loadExpressPreset);
    connect(format, &QPushButton::clicked, this, &ApiTesterPanel::formatRequestJson);
    connect(validate, &QPushButton::clicked, this, &ApiTesterPanel::validateRequestJson);
    connect(copyResponse, &QPushButton::clicked, this, [this] { QGuiApplication::clipboard()->setText(m_rawResponse->toPlainText()); });
}

QWidget* ApiTesterPanel::buildKeyValueTab(const QString&, QTableWidget*& table) {
    auto* page = new QWidget(this);
    auto* layout = new QVBoxLayout(page);
    layout->setContentsMargins(6, 6, 6, 6);
    auto* actions = new QHBoxLayout;
    auto* add = new NeonButton("+ ADD ROW", page);
    auto* remove = new NeonButton("REMOVE SELECTED", page, true);
    actions->addWidget(add);
    actions->addWidget(remove);
    actions->addStretch();
    layout->addLayout(actions);
    table = makeKeyValueTable(page);
    layout->addWidget(table, 1);
    addKeyValueRow(table);
    connect(add, &QPushButton::clicked, this, [this, table] { addKeyValueRow(table); });
    connect(remove, &QPushButton::clicked, this, [table] {
        const auto rows = table->selectionModel()->selectedRows();
        for (auto it = rows.crbegin(); it != rows.crend(); ++it) table->removeRow(it->row());
        if (table->rowCount() == 0) table->insertRow(0);
    });
    return page;
}

void ApiTesterPanel::addKeyValueRow(QTableWidget* table, const QString& key, const QString& value) {
    const int row = table->rowCount();
    table->insertRow(row);
    auto* enabled = new QTableWidgetItem;
    enabled->setFlags(Qt::ItemIsEnabled | Qt::ItemIsUserCheckable | Qt::ItemIsSelectable);
    enabled->setCheckState(Qt::Checked);
    table->setItem(row, 0, enabled);
    table->setItem(row, 1, new QTableWidgetItem(key));
    table->setItem(row, 2, new QTableWidgetItem(value));
}

void ApiTesterPanel::sendRequest() {
    if (m_reply) return;
    QString method = m_method->currentText().trimmed().toUpper();
    static const QRegularExpression methodToken("^[A-Z][A-Z0-9!#$%&'*+.^_`|~-]*$");
    if (!methodToken.match(method).hasMatch()) {
        m_resultLabel->setStyleSheet("color:#ff6bac;");
        m_resultLabel->setText("ERROR  •  Enter a valid HTTP method");
        return;
    }
    const int methodIndex = m_method->findText(method, Qt::MatchFixedString);
    if (methodIndex >= 0) m_method->setCurrentIndex(methodIndex);
    else m_method->setEditText(method);

    const QString typedUrl = m_url->text().trimmed();
    if (typedUrl.isEmpty()) {
        m_resultLabel->setStyleSheet("color:#ff6bac;");
        m_resultLabel->setText("ERROR  •  Enter a request URL");
        return;
    }
    QUrl url = QUrl::fromUserInput(typedUrl);
    if (!url.isValid() || url.host().isEmpty()) {
        m_resultLabel->setStyleSheet("color:#ff6bac;");
        m_resultLabel->setText("ERROR  •  URL is not valid");
        return;
    }

    QUrlQuery query(url);
    for (int row = 0; row < m_params->rowCount(); ++row) {
        const auto* enabled = m_params->item(row, 0);
        const QString key = m_params->item(row, 1) ? m_params->item(row, 1)->text().trimmed() : QString();
        const QString value = m_params->item(row, 2) ? m_params->item(row, 2)->text() : QString();
        if (enabled && enabled->checkState() == Qt::Checked && !key.isEmpty()) query.addQueryItem(key, value);
    }

    QNetworkRequest request;
    const int auth = m_authType->currentIndex();
    QString apiKeyLocation;
    if (auth == 1 && !m_bearerToken->text().trimmed().isEmpty())
        request.setRawHeader("Authorization", ("Bearer " + m_bearerToken->text().trimmed()).toUtf8());
    else if (auth == 2) {
        const QByteArray credentials = (m_basicUser->text() + ":" + m_basicPassword->text()).toUtf8().toBase64();
        request.setRawHeader("Authorization", "Basic " + credentials);
    } else if (auth == 3 && !m_apiKeyName->text().trimmed().isEmpty()) {
        if (m_apiKeyLocation->currentIndex() == 1) {
            query.addQueryItem(m_apiKeyName->text().trimmed(), m_apiKeyValue->text());
            apiKeyLocation = "query";
        } else {
            request.setRawHeader(m_apiKeyName->text().trimmed().toUtf8(), m_apiKeyValue->text().toUtf8());
            apiKeyLocation = "header";
        }
    }
    url.setQuery(query);
    request.setUrl(url);
    request.setAttribute(QNetworkRequest::RedirectPolicyAttribute, QNetworkRequest::NoLessSafeRedirectPolicy);
    request.setRawHeader("User-Agent", "Z Code API Workbench/1.0");
    bool hasContentType = false;
    for (int row = 0; row < m_headers->rowCount(); ++row) {
        const auto* enabled = m_headers->item(row, 0);
        const QString key = m_headers->item(row, 1) ? m_headers->item(row, 1)->text().trimmed() : QString();
        const QString value = m_headers->item(row, 2) ? m_headers->item(row, 2)->text() : QString();
        if (!enabled || enabled->checkState() != Qt::Checked || key.isEmpty()) continue;
        request.setRawHeader(key.toUtf8(), value.toUtf8());
        if (key.compare("Content-Type", Qt::CaseInsensitive) == 0) hasContentType = true;
    }
    if (auth == 3 && apiKeyLocation == "header")
        request.setRawHeader(m_apiKeyName->text().trimmed().toUtf8(), m_apiKeyValue->text().toUtf8());

    QByteArray body;
    if (m_bodyType->currentIndex() == 0) {
        const QString bodyText = m_body->toPlainText().trimmed();
        if (!bodyText.isEmpty()) {
            QJsonParseError parseError;
            const QJsonDocument document = parseJson(bodyText, &parseError);
            if (parseError.error != QJsonParseError::NoError || document.isNull()) {
                m_resultLabel->setStyleSheet("color:#ff6bac;");
                m_resultLabel->setText("INVALID JSON  •  " + parseError.errorString());
                return;
            }
            body = document.toJson(QJsonDocument::Compact);
            if (!hasContentType) request.setHeader(QNetworkRequest::ContentTypeHeader, "application/json");
        }
    } else if (m_bodyType->currentIndex() == 1) {
        body = m_body->toPlainText().toUtf8();
    }

    if (method == "GET" || method == "HEAD") body.clear();
    m_cancelled = false;
    m_timedOut = false;
    m_elapsed.start();
    // Use Qt's dedicated operations for the common methods so request bodies
    // (especially FastAPI JSON POST bodies) follow the normal HTTP code path.
    if (method == "GET") m_reply = m_network->get(request);
    else if (method == "HEAD") m_reply = m_network->head(request);
    else if (method == "POST") m_reply = m_network->post(request, body);
    else if (method == "PUT") m_reply = m_network->put(request, body);
    else if (method == "DELETE" && body.isEmpty()) m_reply = m_network->deleteResource(request);
    else m_reply = m_network->sendCustomRequest(request, method.toUtf8(), body);
    setBusy(true);
    m_resultLabel->setStyleSheet("color:#f9f871;");
    m_resultLabel->setText("SENDING  •  " + method + " " + url.toString());
    m_durationLabel->setText("…");
    m_timeout->start();
    addHistoryEntry(method, m_url->text().trimmed());
    connect(m_reply, &QNetworkReply::finished, this, [this, reply = m_reply] { finishRequest(reply); });
}

void ApiTesterPanel::finishRequest(QNetworkReply* reply) {
    if (!reply) return;
    m_timeout->stop();
    const QByteArray body = reply->readAll();
    const int status = reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
    const QString reason = reply->attribute(QNetworkRequest::HttpReasonPhraseAttribute).toString();
    const int elapsedMs = int(m_elapsed.elapsed());
    const auto headers = reply->rawHeaderPairs();
    m_responseHeaders->setRowCount(0);
    for (const auto& header : headers) {
        const int row = m_responseHeaders->rowCount();
        m_responseHeaders->insertRow(row);
        m_responseHeaders->setItem(row, 0, new QTableWidgetItem(QString::fromUtf8(header.first)));
        m_responseHeaders->setItem(row, 1, new QTableWidgetItem(QString::fromUtf8(header.second)));
    }

    m_rawResponse->setPlainText(QString::fromUtf8(body));
    QJsonParseError parseError;
    const QJsonDocument json = parseJson(QString::fromUtf8(body), &parseError);
    const bool isJson = parseError.error == QJsonParseError::NoError && !json.isNull();
    if (isJson) {
        m_response->setPlainText(QString::fromUtf8(json.toJson(QJsonDocument::Indented)));
        populateJsonTree(json.isObject() ? QJsonValue(json.object()) : QJsonValue(json.array()));
    } else {
        m_response->setPlainText(QString::fromUtf8(body));
        m_jsonTree->clear();
        auto* root = new QTreeWidgetItem(QStringList{"Response", "Not a JSON object or array"});
        m_jsonTree->addTopLevelItem(root);
    }

    if (m_cancelled) {
        m_resultLabel->setStyleSheet("color:#f9f871;");
        m_resultLabel->setText("REQUEST CANCELLED");
    } else if (m_timedOut) {
        m_resultLabel->setStyleSheet("color:#ff6bac;");
        m_resultLabel->setText("REQUEST TIMED OUT  •  30 seconds");
    } else if (status > 0) {
        if (status == 422) {
            m_resultLabel->setStyleSheet("color:#ff6bac;");
            m_resultLabel->setText("HTTP 422  •  Server rejected request data; inspect response JSON for field details");
        } else {
            const bool success = status < 400;
            m_resultLabel->setStyleSheet(success ? "color:#a8ff60;" : "color:#ff6bac;");
            m_resultLabel->setText(QString("%1  %2%3").arg(success ? "HTTP" : "HTTP ERROR").arg(status)
                                       .arg(reason.isEmpty() ? QString() : "  " + reason));
        }
    } else {
        m_resultLabel->setStyleSheet("color:#ff6bac;");
        m_resultLabel->setText("NETWORK ERROR  •  " + reply->errorString());
    }
    m_durationLabel->setText(QString("%1 ms  •  %2 bytes").arg(elapsedMs).arg(body.size()));
    setBusy(false);
    if (m_reply == reply) m_reply = nullptr;
    m_cancelled = false;
    m_timedOut = false;
    reply->deleteLater();
}

void ApiTesterPanel::cancelRequest() {
    if (!m_reply) return;
    m_timeout->stop();
    m_cancelled = true;
    m_reply->abort();
    m_resultLabel->setStyleSheet("color:#f9f871;");
    m_resultLabel->setText("REQUEST CANCELLED");
}

void ApiTesterPanel::addHistoryEntry(const QString& method, const QString& url) {
    QJsonObject object{{"method", method}, {"url", url}};
    const QString encoded = QString::fromUtf8(QJsonDocument(object).toJson(QJsonDocument::Compact));
    QStringList entries;
    for (int i = 1; i < m_history->count(); ++i) {
        const QString existing = m_history->itemData(i).toString();
        if (existing != encoded) entries << existing;
    }
    entries.prepend(encoded);
    while (entries.size() > 30) entries.removeLast();
    QSettings settings;
    settings.setValue("ApiTester/history", entries);

    const QSignalBlocker blocker(m_history);
    m_history->clear();
    m_history->addItem("RECENT REQUESTS");
    for (const QString& entry : entries) {
        const QJsonObject saved = QJsonDocument::fromJson(entry.toUtf8()).object();
        m_history->addItem(saved.value("method").toString() + "  " + saved.value("url").toString(), entry);
    }
    m_history->setCurrentIndex(0);
}

void ApiTesterPanel::loadHistory(int index) {
    if (index <= 0) return;
    const QJsonObject entry = QJsonDocument::fromJson(m_history->itemData(index).toString().toUtf8()).object();
    if (entry.isEmpty()) return;
    const int method = m_method->findText(entry.value("method").toString());
    if (method >= 0) m_method->setCurrentIndex(method);
    m_url->setText(entry.value("url").toString());
}

void ApiTesterPanel::loadFastApiPreset() {
    m_method->setCurrentText("GET");
    m_url->setText("http://127.0.0.1:8000/openapi.json");
}

void ApiTesterPanel::loadExpressPreset() {
    m_method->setCurrentText("GET");
    m_url->setText("http://127.0.0.1:3000/");
}

void ApiTesterPanel::formatRequestJson() {
    QJsonParseError error;
    const QJsonDocument document = parseJson(m_body->toPlainText(), &error);
    if (error.error != QJsonParseError::NoError || document.isNull()) {
        m_resultLabel->setStyleSheet("color:#ff6bac;");
        m_resultLabel->setText("INVALID JSON  •  " + error.errorString());
        return;
    }
    m_body->setPlainText(QString::fromUtf8(document.toJson(QJsonDocument::Indented)));
    m_resultLabel->setStyleSheet("color:#a8ff60;");
    m_resultLabel->setText("JSON FORMATTED");
}

void ApiTesterPanel::validateRequestJson() {
    QJsonParseError error;
    const QJsonDocument document = parseJson(m_body->toPlainText(), &error);
    const bool valid = error.error == QJsonParseError::NoError && !document.isNull();
    m_resultLabel->setStyleSheet(valid ? "color:#a8ff60;" : "color:#ff6bac;");
    m_resultLabel->setText(valid ? "JSON VALID" : "INVALID JSON  •  " + error.errorString());
}

void ApiTesterPanel::populateJsonTree(const QJsonValue& value) {
    m_jsonTree->clear();
    int count = 0;
    auto* root = new QTreeWidgetItem(QStringList{"Response", jsonType(value)});
    m_jsonTree->addTopLevelItem(root);
    if (value.isObject()) {
        const QJsonObject object = value.toObject();
        for (auto it = object.begin(); it != object.end() && count < 5000; ++it)
            addJsonTreeValue(root, it.key(), it.value(), 0, count);
    } else if (value.isArray()) {
        const QJsonArray array = value.toArray();
        for (int i = 0; i < array.size() && count < 5000; ++i)
            addJsonTreeValue(root, QString::number(i), array[i], 0, count);
    }
    m_jsonTree->expandToDepth(1);
}

void ApiTesterPanel::addJsonTreeValue(QTreeWidgetItem* parent, const QString& key, const QJsonValue& value, int depth, int& count) {
    if (depth > 20 || count >= 5000) return;
    auto* item = new QTreeWidgetItem(parent, {key, value.isObject() || value.isArray() ? jsonType(value) : jsonValueText(value)});
    ++count;
    if (value.isObject()) {
        const QJsonObject object = value.toObject();
        for (auto it = object.begin(); it != object.end() && count < 5000; ++it)
            addJsonTreeValue(item, it.key(), it.value(), depth + 1, count);
    } else if (value.isArray()) {
        const QJsonArray array = value.toArray();
        for (int i = 0; i < array.size() && count < 5000; ++i)
            addJsonTreeValue(item, QString::number(i), array[i], depth + 1, count);
    }
}

void ApiTesterPanel::setBusy(bool busy) {
    m_send->setEnabled(!busy);
    m_cancel->setEnabled(busy);
}
