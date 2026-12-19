#pragma once
#include <QElapsedTimer>
#include <QOpenGLWidget>
#include <QTimer>
#include <QVector>

class QProcess;

// Live host telemetry for CPU, RAM, GPU (where exposed), and network throughput.
class SysMonitor : public QOpenGLWidget {
    Q_OBJECT
public:
    explicit SysMonitor(QWidget* parent = nullptr);
    void setActive(bool active);
    void setFrameInterval(int ms) { m_frameTimer.setInterval(qMax(200, ms)); }
    QSize minimumSizeHint() const override { return QSize(240, 190); }

protected:
    void paintEvent(QPaintEvent*) override;
    void showEvent(QShowEvent*) override;
    void hideEvent(QHideEvent*) override;

private:
    struct CpuTimes { quint64 busy = 0, total = 0; };
    void sample();
    void frame();
    void discoverHardware();
    void sampleGpu();

    QVector<CpuTimes> m_prev;
    QVector<float> m_core, m_coreDisp;
    QVector<float> m_cpuHist, m_rxHist, m_txHist;
    float m_cpu = 0, m_cpuDisp = 0, m_mem = 0, m_memDisp = 0, m_gpu = 0, m_gpuDisp = 0;
    double m_memUsed = 0, m_memTotal = 0;
    quint64 m_rx = 0, m_tx = 0;
    double m_rxRate = 0, m_txRate = 0;
    QString m_uptime, m_load, m_cpuModel, m_gpuModel, m_gpuBusyFile;
    QTimer m_frameTimer, m_sampleTimer;
    QProcess *m_gpuQuery = nullptr;
    QElapsedTimer m_clock;
    bool m_haveNet = false;
    bool m_hasGpuUsage = false;
    bool m_nvidiaGpu = false;
    bool m_active = false;
};

// Sweeping proximity radar. Blips spawn randomly and whenever the terminal produces output.
class RadarWidget : public QOpenGLWidget {
    Q_OBJECT
public:
    explicit RadarWidget(QWidget* parent = nullptr);
    void setActive(bool active);
    void setFrameInterval(int ms) { m_timer.setInterval(qMax(120, ms)); }
    QSize minimumSizeHint() const override { return QSize(160, 150); }

public slots:
    void ping();

protected:
    void paintEvent(QPaintEvent*) override;

private:
    struct Blip { float ang, rad, flash, ttl; QString label; bool hostile; };
    void addBlip();
    void tick();

    QTimer m_timer;
    float m_sweep = 0;
    int m_spawn = 0;
    QVector<Blip> m_blips;
    QElapsedTimer m_lastPing;
    bool m_active = false;
};
