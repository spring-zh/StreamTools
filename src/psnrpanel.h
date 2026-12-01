#pragma once
#include "framepsnr.h"
#include <QFutureWatcher>
#include <QThreadPool>
#include <QTimer>
#include <QWidget>
#include <functional>
class QLabel;
class QPushButton;
class QSpinBox;
namespace bitscope {
class PsnrPanel final : public QWidget {
    Q_OBJECT
public:
    explicit PsnrPanel(QWidget *parent=nullptr);
    ~PsnrPanel() override;
    void setStream(StreamPtr stream);
    void setFrame(int index);
    bool isBusy() const {return m_busy;}
    void setPreviewIdleCheck(std::function<bool()> check){m_previewIdle=std::move(check);}
protected:
    void hideEvent(QHideEvent *event) override;
private:
    friend struct PsnrPanelTest;
    void chooseReference();
    void request();
    void start();
    void cancel();
    void refresh();
    QString cacheKey() const;
    StreamPtr m_stream;
    QString m_reference;
    RawVideoFormat m_format;
    int m_frame=-1;
    bool m_busy=false, m_pending=false;
    QLabel *m_referenceLabel=nullptr,*m_result=nullptr;
    QPushButton *m_compute=nullptr,*m_cancel=nullptr;
    QSpinBox *m_offset=nullptr,*m_pocStep=nullptr;
    QThreadPool m_pool;
    QFutureWatcher<FramePsnrResult> m_watcher;
    QTimer m_delay;
    std::shared_ptr<std::atomic_bool> m_stop;
    QMap<QString,FramePsnrResult> m_cache;
    QString m_activeKey;
    std::function<bool()> m_previewIdle;
};
}
