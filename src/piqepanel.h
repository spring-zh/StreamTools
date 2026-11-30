#pragma once
#include "piqe.h"
#include <QFutureWatcher>
#include <QMap>
#include <QThreadPool>
#include <QTimer>
#include <QWidget>
#include <functional>
class QLabel;
class QPushButton;
namespace bitscope {
class QualityMap;
class PiqePanel final : public QWidget {
    Q_OBJECT
public:
    explicit PiqePanel(QWidget *parent=nullptr);
    ~PiqePanel() override;
    void setStream(StreamPtr stream);
    void setFrame(int frame);
    bool isBusy() const {return m_busy;}
    void setPreviewIdleCheck(std::function<bool()> check){m_previewIdle=std::move(check);}
protected:
    void hideEvent(QHideEvent *event) override;
private:
    friend struct PiqePanelTest;
    void request();
    void start();
    void cancel();
    void refresh();
    QString cacheKey() const;
    StreamPtr m_stream;
    int m_frame=-1;
    bool m_busy=false,m_pending=false;
    QLabel *m_result=nullptr;
    QPushButton *m_compute=nullptr,*m_cancel=nullptr;
    QualityMap *m_map=nullptr;
    QThreadPool m_pool;
    QFutureWatcher<PiqeResult> m_watcher;
    QTimer m_delay;
    std::shared_ptr<std::atomic_bool> m_stop;
    QMap<QString,PiqeResult> m_cache;
    QString m_activeKey;
    std::function<bool()> m_previewIdle;
};
}
