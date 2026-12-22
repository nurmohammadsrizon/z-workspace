#include "Monitors.h"
#include "Theme.h"

#include <QFile>
#include <QHideEvent>
#include <QConicalGradient>
#include <QLinearGradient>
#include <QPainter>
#include <QPainterPath>
#include <QProcess>
#include <QRandomGenerator>
#include <QSysInfo>
#include <QShowEvent>
#include <QThread>
#include <algorithm>
#include <cmath>
#include <vector>

#ifdef Q_OS_WIN
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <iphlpapi.h>
#endif

namespace {
constexpr int kHist = 60;

QFont mono(int pt, bool bold = false) {
    QFont f("Bahnschrift");
    f.setStyleHint(QFont::SansSerif, QFont::PreferAntialias);
    f.setStretch(QFont::SemiCondensed);
    f.setPointSize(pt);
    f.setBold(bold);
    return f;
}

QString human(double bytesPerSec) {
    const char* u[] = {"B/s", "KB/s", "MB/s", "GB/s"};
    int i = 0;
    while (bytesPerSec >= 1024 && i < 3) { bytesPerSec /= 1024; ++i; }
    return QString("%1 %2").arg(bytesPerSec, 0, 'f', i == 0 ? 0 : 1).arg(u[i]);
}

void pushHist(QVector<float>& h, float v) {
    h.push_back(v);
    while (h.size() > kHist) h.removeFirst();
}

void drawGraph(QPainter& p, const QRectF& r, const QVector<float>& h, const QColor& c, float maxv) {
    p.setPen(QPen(withAlpha(c, 28), 1));
    for (int i = 1; i < 4; ++i) p.drawLine(QPointF(r.left(), r.top() + r.height() * i / 4), QPointF(r.right(), r.top() + r.height() * i / 4));
    p.setPen(QPen(withAlpha(c, 60), 1));
    p.drawRect(r);
    if (h.size() < 2 || maxv <= 0) return;

    const qreal step = r.width() / (kHist - 1);
    QPainterPath line, area;
    for (int i = 0; i < h.size(); ++i) {
        const qreal x = r.right() - (h.size() - 1 - i) * step;
        const qreal y = r.bottom() - r.height() * std::min(1.0f, h[i] / maxv);
        if (i == 0) { line.moveTo(x, y); area.moveTo(x, r.bottom()); area.lineTo(x, y); }
        else { line.lineTo(x, y); area.lineTo(x, y); }
    }
    area.lineTo(r.right(), r.bottom());
    area.closeSubpath();

    QLinearGradient g(0, r.top(), 0, r.bottom());
    g.setColorAt(0, withAlpha(c, 100));
    g.setColorAt(1, withAlpha(c, 0));
    p.fillPath(area, g);
    p.setBrush(Qt::NoBrush);
    p.setPen(QPen(withAlpha(c, 30), 6)); p.drawPath(line);
    p.setPen(QPen(withAlpha(c, 70), 3.5)); p.drawPath(line);
    p.setPen(QPen(c.lighter(115), 1.5)); p.drawPath(line);
}
}  // namespace

// ───────────────────────────── SysMonitor ─────────────────────────────

SysMonitor::SysMonitor(QWidget* parent) : QWidget(parent) {
    // A plain raster widget: a QOpenGLWidget here conflicts with the Chromium view
    // used by Web Link (one window can only use one graphics API) and stays blank.
    m_frameTimer.setInterval(250);
    m_sampleTimer.setInterval(1000);
    connect(&m_frameTimer, &QTimer::timeout, this, [this] { frame(); });
    connect(&m_sampleTimer, &QTimer::timeout, this, [this] { sample(); });
    m_clock.start();
    discoverHardware();
    sample();
}

void SysMonitor::showEvent(QShowEvent* event) {
    QWidget::showEvent(event);
    setActive(true);
}

void SysMonitor::hideEvent(QHideEvent* event) {
    setActive(false);
    QWidget::hideEvent(event);
}

void SysMonitor::setActive(bool active) {
    if (m_active == active) return;
    m_active = active;
    if (active) {
        sample();
        m_frameTimer.start();
        m_sampleTimer.start();
        update();
    } else {
        m_frameTimer.stop();
        m_sampleTimer.stop();
    }
}

void SysMonitor::discoverHardware() {
#ifdef Q_OS_WIN
    m_cpuModel = QSysInfo::currentCpuArchitecture().toUpper() + " Windows CPU";
    m_gpuModel = "GPU telemetry unavailable";
    return;
#else
    QFile cpu("/proc/cpuinfo");
    if (cpu.open(QIODevice::ReadOnly | QIODevice::Text)) {
        // /proc files report a size of 0, so read them whole instead of looping on atEnd().
        for (const QByteArray& raw : cpu.readAll().split('\n')) {
            const QString line = QString::fromUtf8(raw).trimmed();
            if (line.startsWith("model name") || line.startsWith("Hardware")) {
                m_cpuModel = line.section(':', 1).trimmed();
                break;
            }
        }
    }
    if (m_cpuModel.isEmpty()) m_cpuModel = "Linux CPU";

    for (int card = 0; card < 16; ++card) {
        const QString busy = QString("/sys/class/drm/card%1/device/gpu_busy_percent").arg(card);
        if (QFile::exists(busy)) {
            m_gpuBusyFile = busy;
            m_gpuModel = QString("DRM GPU %1").arg(card);
            m_hasGpuUsage = true;
            break;
        }
    }

    QProcess probe;
    probe.start("nvidia-smi", {"--query-gpu=name", "--format=csv,noheader"});
    if (probe.waitForFinished(250) && probe.exitCode() == 0) {
        const QString name = QString::fromUtf8(probe.readAllStandardOutput()).split('\n').value(0).trimmed();
        if (!name.isEmpty()) {
            m_gpuModel = name;
            m_nvidiaGpu = true;
            m_hasGpuUsage = true;
        }
    }
    if (m_nvidiaGpu) {
        m_gpuQuery = new QProcess(this);
        connect(m_gpuQuery, QOverload<int, QProcess::ExitStatus>::of(&QProcess::finished), this,
                [this](int, QProcess::ExitStatus) {
                    const float pct = QString::fromUtf8(m_gpuQuery->readAllStandardOutput())
                                          .split('\n').value(0).trimmed().toFloat();
                    m_gpu = qBound(0.f, pct / 100.f, 1.f);
                });
    }
    if (m_gpuModel.isEmpty()) m_gpuModel = "GPU telemetry unavailable";
#endif
}

void SysMonitor::sampleGpu() {
#ifdef Q_OS_WIN
    m_gpu = 0.f;
    return;
#else
    if (!m_gpuBusyFile.isEmpty()) {
        QFile busy(m_gpuBusyFile);
        if (busy.open(QIODevice::ReadOnly)) m_gpu = qBound(0.f, QString::fromUtf8(busy.readAll()).trimmed().toFloat() / 100.f, 1.f);
        return;
    }
    if (!m_nvidiaGpu || !m_gpuQuery || m_gpuQuery->state() != QProcess::NotRunning) return;
    m_gpuQuery->start("nvidia-smi", {"--query-gpu=utilization.gpu", "--format=csv,noheader,nounits"});
#endif
}

void SysMonitor::sample() {
#ifdef Q_OS_WIN
    FILETIME idleTime{}, kernelTime{}, userTime{};
    if (GetSystemTimes(&idleTime, &kernelTime, &userTime)) {
        auto asTicks = [](const FILETIME& value) {
            return (quint64(value.dwHighDateTime) << 32) | quint64(value.dwLowDateTime);
        };
        const quint64 idle = asTicks(idleTime);
        const quint64 kernel = asTicks(kernelTime);
        const quint64 user = asTicks(userTime);
        const CpuTimes current{kernel + user - idle, kernel + user};
        if (!m_prev.isEmpty()) {
            const quint64 totalDelta = current.total - m_prev[0].total;
            const quint64 busyDelta = current.busy - m_prev[0].busy;
            m_cpu = totalDelta ? qBound(0.f, float(double(busyDelta) / double(totalDelta)), 1.f) : 0.f;
            pushHist(m_cpuHist, m_cpu);
        }
        m_prev = {current};
        m_core = {m_cpu};
        if (m_coreDisp.size() != 1) m_coreDisp = {0.f};
    }

    MEMORYSTATUSEX memory{};
    memory.dwLength = sizeof(memory);
    if (GlobalMemoryStatusEx(&memory)) {
        m_memTotal = double(memory.ullTotalPhys) / (1024.0 * 1024.0 * 1024.0);
        m_memUsed = double(memory.ullTotalPhys - memory.ullAvailPhys) / (1024.0 * 1024.0 * 1024.0);
        m_mem = memory.ullTotalPhys ? float(double(memory.ullTotalPhys - memory.ullAvailPhys) / double(memory.ullTotalPhys)) : 0.f;
    }

    quint64 rx = 0, tx = 0;
    ULONG tableSize = 0;
    GetIfTable(nullptr, &tableSize, FALSE);
    if (tableSize > 0) {
        std::vector<unsigned char> tableBuffer(tableSize);
        auto* table = reinterpret_cast<PMIB_IFTABLE>(tableBuffer.data());
        if (GetIfTable(table, &tableSize, FALSE) == NO_ERROR) {
            for (DWORD i = 0; i < table->dwNumEntries; ++i) {
                const MIB_IFROW& row = table->table[i];
                if (row.dwType == IF_TYPE_SOFTWARE_LOOPBACK || row.dwOperStatus != MIB_IF_OPER_STATUS_OPERATIONAL) continue;
                rx += row.dwInOctets;
                tx += row.dwOutOctets;
            }
        }
    }
    const double dt = qMax(0.2, m_clock.restart() / 1000.0);
    if (m_haveNet) {
        m_rxRate = rx >= m_rx ? double(rx - m_rx) / dt : 0;
        m_txRate = tx >= m_tx ? double(tx - m_tx) / dt : 0;
        pushHist(m_rxHist, float(m_rxRate));
        pushHist(m_txHist, float(m_txRate));
    }
    m_rx = rx; m_tx = tx; m_haveNet = true;

    const quint64 seconds = GetTickCount64() / 1000;
    m_uptime = QString("%1d %2:%3").arg(seconds / 86400).arg((seconds % 86400) / 3600, 2, 10, QChar('0')).arg((seconds % 3600) / 60, 2, 10, QChar('0'));
    m_load = "Windows";
    sampleGpu();
    return;
#else
    // CPU (total + per core)
    QFile st("/proc/stat");
    if (st.open(QIODevice::ReadOnly | QIODevice::Text)) {
        QVector<CpuTimes> cur;
        for (const QByteArray& line : st.readAll().split('\n')) {
            if (!line.startsWith("cpu")) break;
            const QList<QByteArray> f = line.simplified().split(' ');
            quint64 total = 0, idle = 0;
            for (int i = 1; i < f.size() && i <= 8; ++i) {
                const quint64 v = f[i].toULongLong();
                total += v;
                if (i == 4 || i == 5) idle += v;
            }
            cur.push_back({total - idle, total});
        }
        if (m_prev.size() == cur.size() && !cur.isEmpty()) {
            m_core.clear();
            for (int i = 0; i < cur.size(); ++i) {
                const double dt = double(cur[i].total - m_prev[i].total);
                const double db = double(cur[i].busy - m_prev[i].busy);
                const float pct = dt > 0 ? float(db / dt) : 0.f;
                if (i == 0) { m_cpu = pct; pushHist(m_cpuHist, pct); }
                else m_core.push_back(pct);
            }
            if (m_coreDisp.size() != m_core.size()) m_coreDisp = QVector<float>(m_core.size(), 0.f);
        }
        m_prev = cur;
    }

    // Memory
    QFile mi("/proc/meminfo");
    if (mi.open(QIODevice::ReadOnly | QIODevice::Text)) {
        double total = 0, avail = 0;
        for (const QByteArray& l : mi.readAll().split('\n')) {
            if (l.startsWith("MemTotal:")) total = l.simplified().split(' ').value(1).toDouble();
            else if (l.startsWith("MemAvailable:")) avail = l.simplified().split(' ').value(1).toDouble();
        }
        m_memTotal = total / 1048576.0;
        m_memUsed = (total - avail) / 1048576.0;
        m_mem = total > 0 ? float((total - avail) / total) : 0.f;
    }

    sampleGpu();

    // Network
    QFile nd("/proc/net/dev");
    if (nd.open(QIODevice::ReadOnly | QIODevice::Text)) {
        quint64 rx = 0, tx = 0;
        // The two header lines have no ':' and are skipped below.
        for (const QByteArray& raw : nd.readAll().split('\n')) {
            const QString l = QString::fromUtf8(raw);
            const int c = l.indexOf(':');
            if (c < 0) continue;
            if (l.left(c).trimmed() == "lo") continue;
            const QStringList f = l.mid(c + 1).simplified().split(' ');
            if (f.size() > 8) { rx += f[0].toULongLong(); tx += f[8].toULongLong(); }
        }
        const double dt = qMax(0.2, m_clock.restart() / 1000.0);
        if (m_haveNet) {
            m_rxRate = rx >= m_rx ? double(rx - m_rx) / dt : 0;
            m_txRate = tx >= m_tx ? double(tx - m_tx) / dt : 0;
            pushHist(m_rxHist, float(m_rxRate));
            pushHist(m_txHist, float(m_txRate));
        }
        m_rx = rx; m_tx = tx; m_haveNet = true;
    }

    QFile up("/proc/uptime");
    if (up.open(QIODevice::ReadOnly)) {
        const qint64 s = qint64(up.readAll().split(' ').value(0).toDouble());
        m_uptime = QString("%1d %2:%3").arg(s / 86400).arg((s % 86400) / 3600, 2, 10, QChar('0')).arg((s % 3600) / 60, 2, 10, QChar('0'));
    }
    QFile la("/proc/loadavg");
    if (la.open(QIODevice::ReadOnly)) {
        const QList<QByteArray> f = la.readAll().split(' ');
        m_load = QString("%1 %2 %3").arg(QString(f.value(0)), QString(f.value(1)), QString(f.value(2)));
    }
#endif
}

void SysMonitor::frame() {
    m_cpuDisp += (m_cpu - m_cpuDisp) * 0.45f;
    m_memDisp += (m_mem - m_memDisp) * 0.45f;
    m_gpuDisp += (m_gpu - m_gpuDisp) * 0.12f;
    for (int i = 0; i < m_coreDisp.size() && i < m_core.size(); ++i) m_coreDisp[i] += (m_core[i] - m_coreDisp[i]) * 0.18f;
    update();
}

void SysMonitor::paintEvent(QPaintEvent*) {
    QPainter p(this);
    p.fillRect(rect(), tint(QColor(3, 8, 22)));
    p.setRenderHint(QPainter::Antialiasing);
    const Theme& th = Theme::I();
    const int W = width();

    // Headline gauges: how much of the whole computer's CPU and RAM is in use.
    constexpr int kGauges = 130;
    auto gauge = [&](qreal centreX, float value, const QColor& colour, const QString& name, const QString& detail) {
        const QRectF ring(centreX - 44, 8, 88, 88);
        p.setBrush(Qt::NoBrush);
        p.setPen(QPen(withAlpha(colour, 40), 9, Qt::SolidLine, Qt::FlatCap));
        p.drawEllipse(ring);
        p.setPen(QPen(colour, 9, Qt::SolidLine, Qt::FlatCap));
        p.drawArc(ring, 90 * 16, -int(qBound(0.f, value, 1.f) * 360 * 16));
        p.setFont(mono(17, true));
        p.setPen(colour);
        p.drawText(ring, Qt::AlignCenter, QString("%1%").arg(qRound(value * 100)));
        p.setFont(mono(8, true));
        p.drawText(QRectF(centreX - W / 4.0, 101, W / 2.0, 14), Qt::AlignCenter, name);
        p.setFont(mono(7));
        p.setPen(withAlpha(colour, 170));
        p.drawText(QRectF(centreX - W / 4.0, 114, W / 2.0, 12), Qt::AlignCenter, detail);
    };
    gauge(W * 0.25, m_cpuDisp, th.primary, "CPU USAGE", QString("%1 CORES").arg(QThread::idealThreadCount()));
    gauge(W * 0.75, m_memDisp, th.accent, "RAM USAGE", QString("%1 / %2 GB").arg(m_memUsed, 0, 'f', 1).arg(m_memTotal, 0, 'f', 1));
    p.translate(0, kGauges);
    const int H = height() - kGauges;

    // CPU
    p.setFont(mono(8, true));
    p.setPen(th.primary);
    p.drawText(QPointF(0, 11), QString("CPU  %1%").arg(int(m_cpuDisp * 100), 3));
    p.setPen(withAlpha(th.primary, 140));
    p.drawText(QRectF(0, 0, W, 14), Qt::AlignRight,
               QString("%1 CORES  //  %2").arg(QThread::idealThreadCount()).arg(m_cpuModel.left(26)));
    drawGraph(p, QRectF(0, 17, W, 34), m_cpuHist, th.primary, 1.0f);

    // Per-core bars
    const int n = m_coreDisp.size();
    if (n > 0) {
        const qreal gap = 3, bw = (W - gap * (n - 1)) / n, top = 57, bh = 18;
        for (int i = 0; i < n; ++i) {
            const qreal x = i * (bw + gap);
            const float v = std::min(1.f, m_coreDisp[i]);
            p.setPen(QPen(withAlpha(th.primary, 50), 1));
            p.setBrush(Qt::NoBrush);
            p.drawRect(QRectF(x, top, bw, bh));
            QColor c = th.primary;
            if (v > 0.7f) c = th.accent;
            if (v > 0.9f) c = th.secondary;
            p.fillRect(QRectF(x + 1, top + bh - bh * v, bw - 1, bh * v), withAlpha(c, 210));
        }
    }

    // Memory — segmented cells
    p.setFont(mono(8, true));
    p.setPen(th.accent);
    p.drawText(QPointF(0, 91), QString("RAM  %1%  //  %2 / %3 GB").arg(int(m_memDisp * 100)).arg(m_memUsed, 0, 'f', 1).arg(m_memTotal, 0, 'f', 1));
    const int cells = 28;
    const qreal cw = (W - (cells - 1) * 2.0) / cells;
    for (int i = 0; i < cells; ++i) {
        const bool on = (i + 0.5) / cells <= m_memDisp;
        QColor c = i > cells * 0.85 ? th.secondary : (i > cells * 0.65 ? th.accent : th.primary);
        p.fillRect(QRectF(i * (cw + 2), 96, cw, 8), on ? withAlpha(c, 220) : withAlpha(c, 32));
    }

    // GPU — only reports a percentage when the installed driver exposes a real metric.
    p.setPen(m_hasGpuUsage ? th.secondary : withAlpha(th.secondary, 130));
    p.drawText(QPointF(0, 122), m_hasGpuUsage
               ? QString("GPU  %1%  //  %2").arg(int(m_gpuDisp * 100)).arg(m_gpuModel.left(25))
               : QString("GPU  N/A  //  %1").arg(m_gpuModel.left(25)));
    p.fillRect(QRectF(0, 127, W * m_gpuDisp, 6), withAlpha(th.secondary, 210));
    p.setPen(QPen(withAlpha(th.secondary, 65), 1));
    p.drawRect(QRectF(0, 127, W - 1, 6));

    // Network
    p.setPen(th.primary);
    p.drawText(QPointF(0, 151), QString::fromUtf8("NET  ▼ ") + human(m_rxRate));
    p.setPen(th.secondary);
    p.drawText(QRectF(0, 140, W, 14), Qt::AlignRight, QString::fromUtf8("▲ ") + human(m_txRate));
    float mx = 1024.f;
    for (float v : m_rxHist) mx = std::max(mx, v);
    for (float v : m_txHist) mx = std::max(mx, v);
    const qreal gh = std::max(20, H - 158 - 16);
    drawGraph(p, QRectF(0, 157, W, gh), m_rxHist, th.primary, mx);
    drawGraph(p, QRectF(0, 157, W, gh), m_txHist, th.secondary, mx);

    p.setFont(mono(7));
    p.setPen(withAlpha(th.primary, 140));
    p.drawText(QPointF(0, H - 3), QString("UP %1   LOAD %2").arg(m_uptime, m_load));
}

// ───────────────────────────── RadarWidget ─────────────────────────────

RadarWidget::RadarWidget(QWidget* parent) : QWidget(parent) {
    m_timer.setInterval(120);
    m_lastPing.start();
    for (int i = 0; i < 4; ++i) addBlip();
    connect(&m_timer, &QTimer::timeout, this, [this] { tick(); });
}

void RadarWidget::setActive(bool active) {
    if (m_active == active) return;
    m_active = active;
    if (active) m_timer.start();
    else m_timer.stop();
}

void RadarWidget::addBlip() {
    if (m_blips.size() > 16) return;
    auto* r = QRandomGenerator::global();
    Blip b;
    b.ang = float(r->bounded(360));
    b.rad = 0.18f + float(r->generateDouble()) * 0.78f;
    b.flash = 0.f;
    b.ttl = 1.f;
    b.hostile = r->bounded(100) < 30;
    b.label = QString("%1").arg(r->bounded(0x1000, 0xFFFF), 0, 16).toUpper();
    m_blips.push_back(b);
}

void RadarWidget::ping() {
    if (m_lastPing.elapsed() < 250) return;
    m_lastPing.restart();
    addBlip();
}

void RadarWidget::tick() {
    const float step = 3.2f;
    m_sweep = std::fmod(m_sweep + step, 360.f);
    for (auto& b : m_blips) {
        const float d = std::fmod(m_sweep - b.ang + 360.f, 360.f);
        if (d < step) b.flash = 1.f;
        b.flash = std::max(0.f, b.flash - 0.014f);
        b.ttl -= 0.0035f;
    }
    m_blips.erase(std::remove_if(m_blips.begin(), m_blips.end(), [](const Blip& b) { return b.ttl <= 0.f; }), m_blips.end());
    if (++m_spawn > 42) { m_spawn = 0; addBlip(); }
    update();
}

void RadarWidget::paintEvent(QPaintEvent*) {
    QPainter p(this);
    p.fillRect(rect(), tint(QColor(3, 8, 22)));
    p.setRenderHint(QPainter::Antialiasing);
    const Theme& th = Theme::I();

    const qreal r = std::min(width(), height() - 18) / 2.0 - 4;
    const QPointF c(width() / 2.0, r + 4);

    p.setBrush(withAlpha(th.primary, 14));
    p.setPen(Qt::NoPen);
    p.drawEllipse(c, r, r);
    p.setBrush(Qt::NoBrush);
    for (int i = 1; i <= 4; ++i) {
        p.setPen(QPen(withAlpha(th.primary, i == 4 ? 150 : 55), 1));
        p.drawEllipse(c, r * i / 4, r * i / 4);
    }
    p.setPen(QPen(withAlpha(th.primary, 55), 1));
    p.drawLine(QPointF(c.x() - r, c.y()), QPointF(c.x() + r, c.y()));
    p.drawLine(QPointF(c.x(), c.y() - r), QPointF(c.x(), c.y() + r));
    for (int a = 0; a < 360; a += 10) {
        const qreal rad = a * 3.14159265 / 180.0;
        const qreal len = (a % 30 == 0) ? 7 : 3;
        p.drawLine(QPointF(c.x() + (r - len) * std::sin(rad), c.y() - (r - len) * std::cos(rad)),
                   QPointF(c.x() + r * std::sin(rad), c.y() - r * std::cos(rad)));
    }

    // Sweep (clockwise from north; Qt conical angles run counter-clockwise from 3 o'clock)
    QConicalGradient cg(c, 90.0 - m_sweep);
    cg.setColorAt(0.0, withAlpha(th.primary, 170));
    cg.setColorAt(0.14, withAlpha(th.primary, 0));
    cg.setColorAt(1.0, withAlpha(th.primary, 0));
    p.setPen(Qt::NoPen);
    p.setBrush(cg);
    p.drawEllipse(c, r, r);
    const qreal sr = m_sweep * 3.14159265 / 180.0;
    p.setPen(QPen(QColor(255, 255, 255, 200), 1.5));
    p.drawLine(c, QPointF(c.x() + r * std::sin(sr), c.y() - r * std::cos(sr)));

    // Blips
    p.setFont(mono(8));
    for (const Blip& b : m_blips) {
        const qreal a = b.ang * 3.14159265 / 180.0;
        const QPointF pt(c.x() + b.rad * r * std::sin(a), c.y() - b.rad * r * std::cos(a));
        const QColor col = b.hostile ? th.secondary : th.accent;
        const int alpha = int(std::min(1.f, b.ttl) * 90 + b.flash * 165);
        p.setPen(Qt::NoPen);
        p.setBrush(withAlpha(col, alpha));
        p.drawEllipse(pt, 3, 3);
        if (b.flash > 0.05f) {
            p.setBrush(Qt::NoBrush);
            p.setPen(QPen(withAlpha(col, int(b.flash * 200)), 1));
            p.drawEllipse(pt, 3 + (1 - b.flash) * 12, 3 + (1 - b.flash) * 12);
        }
        p.setPen(withAlpha(col, 140 + int(b.flash * 115)));
        p.drawText(pt + QPointF(6, -4), "0x" + b.label);
    }

    p.setFont(mono(7));
    p.setPen(withAlpha(th.primary, 170));
    p.drawText(QRectF(0, height() - 14, width(), 14), Qt::AlignHCenter | Qt::AlignVCenter,
               QString("TARGETS %1   BRG %2°").arg(m_blips.size(), 2, 10, QChar('0')).arg(int(m_sweep), 3, 10, QChar('0')));
}
