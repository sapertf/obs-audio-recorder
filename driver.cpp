// Test-only module. Never install this in a user's OBS.
#include <QApplication>
#include <QMouseEvent>
#include <QTimer>
#include <QDir>
#include <QAbstractButton>
#include <QDialog>
#include <QVBoxLayout>
#include <QDoubleSpinBox>
#include <QComboBox>
#include <QEventLoop>
#include <QAbstractItemView>
#include "private_mix.hpp"
static float original[3][48000]{};
static unsigned frames[3]{};
static void probe(void*,size_t i,AudioData *data){
    unsigned n=std::min(data->frames,48000u-frames[i]);
    memcpy(original[i]+frames[i],data->data[0],n*sizeof(float));
    frames[i]+=n;
}
extern "C" {
void obs_frontend_add_event_callback(void(*)(int,void*),void *);
void *obs_frontend_get_main_window();
void *obs_frontend_get_profile_config();
void config_set_uint(void *,const char *,const char *,uint64_t);
uint64_t config_get_uint(void *,const char *,const char *);
void blog(int,const char *,...);
}
static QWidget *host;
static QString dest;
static QDialog *dialog;
static void fail(const char *reason){
    blog(100,"[test] FAILED: %s",reason);
    host->close();
}
static QAbstractButton *button(QString name) {
    return host->findChild<QAbstractButton*>(name);
}
static bool click(QString name){
    auto b=button(name);
    if(!b || !b->isVisible() || !b->isEnabled()) return false;
    QPointF point=b->rect().center();
    if(b->isCheckable()) point.setX(8);
    for(bool down : {true,false}){
        QMouseEvent e(down?QEvent::MouseButtonPress:QEvent::MouseButtonRelease,
            point,b->mapToGlobal(point),Qt::LeftButton,down?Qt::LeftButton:Qt::NoButton,Qt::NoModifier);
        QApplication::sendEvent(b,&e);
    }
    return true;
}
static QComboBox *combo(){return host->findChild<QComboBox*>("audioEncoding");}
static bool choose(QString key){
    auto c=combo();
    if(!c || !c->isEnabled() || !c->isVisible()){blog(100,"[test] combo unavailable");return false;}
    int idx=c->findData(key);
    if(idx<0){blog(100,"[test] item not found");return false;}
    auto wait=[](int ms){QEventLoop events; QTimer::singleShot(ms,&events,&QEventLoop::quit); events.exec();};
    auto mouse=[](QWidget *w,QPointF point,bool down){
        QMouseEvent e(down?QEvent::MouseButtonPress:QEvent::MouseButtonRelease,
            point,w->mapToGlobal(point),Qt::LeftButton,down?Qt::LeftButton:Qt::NoButton,Qt::NoModifier);
        QApplication::sendEvent(w,&e);
    };
    QPointF arrow(c->width()-12,c->height()/2);
    mouse(c,arrow,true); wait(50); mouse(c,arrow,false); wait(320);
    auto v=c->view();
    if(!v->isVisible()){blog(100,"[test] popup did not open");return false;}
    auto item=c->model()->index(idx,0);
    v->scrollTo(item);
    auto point=v->visualRect(item).center();
    if(key=="mp3-128") v->window()->grab().save(dest+"/formats.png");
    QMouseEvent move(QEvent::MouseMove,point,v->viewport()->mapToGlobal(point),Qt::NoButton,Qt::NoButton,Qt::NoModifier);
    QApplication::sendEvent(v->viewport(),&move);
    mouse(v->viewport(),point,true); wait(40); mouse(v->viewport(),point,false); wait(60);
    blog(300,"[test] combo requested=%s actual=%s open=%d",key.toUtf8().constData(),c->currentData().toString().toUtf8().constData(),int(v->isVisible()));
    return c->currentData()==key && !v->isVisible();
}
static bool manual(bool enabled){
    if(button("audioCopy")->isEnabled()!=enabled || button("audioCopy")->text()!="複製錄影音軌設定") return false;
    for(int i=1;i<=6;++i)
        if(button(QString("quick%1").arg(i))->isEnabled()!=enabled ||
           button(QString("audioTrack%1").arg(i))->isEnabled()!=enabled) return false;
    return true;
}
static void test(){
    static int step=-3;
    auto cfg=obs_frontend_get_profile_config();
    auto mask=[](){
        unsigned m=0;
        for(int i=0;i<6;++i) if(button(QString("audioTrack%1").arg(i+1))->isChecked()) m|=1u<<i;
        return m;
    };
    int delay=300;
    switch(step++){
    case -3:{
        auto v=button("recordButton"),a=button("audioTakeToggle");
        if(!a || !v || !a->isVisible() || a->y()<=v->y()) return fail("placement");
        a->parentWidget()->grab().save(dest+"/buttons.png");
        if(!click("audioTakeSettings")) return fail("gear");
        break;
    }
    case -2:{
        dialog=host->findChild<QDialog*>("audioTakePanel");
        if(!dialog || !dialog->isVisible()) return fail("settings");
        if(mask()!=2 || button("audioFollow")->isChecked() || !manual(true) || !combo() || combo()->currentData()!="wav-24") return fail("legacy");
        if(!click("audioFollow") || mask()!=7 || !manual(false) || !combo()->isEnabled() || !button("audioAdvanced")->isEnabled()) return fail("follow");
        dialog->grab().save(dest+"/settings.png");
        if(!button("independentMix")->isChecked()) return fail("missing private mode");
        break;
    }
    case -1:{
        config_set_uint(cfg,"AdvOut","RecTracks",5);
        delay=1050;break;
    }
    case 0:{
        if(mask()!=5) return fail("live profile");
        if(!click("audioFollow") || mask()!=2 || !manual(true)) return fail("manual restore");
        if(!click("audioCopy") || mask()!=5 || button("audioFollow")->isChecked()) return fail("copy once");
        config_set_uint(cfg,"AdvOut","RecTracks",7);
        delay=1050;break;
    }
    case 1:{
        if(mask()!=5) return fail("copy isolation");
        if(!click("audioFollow") || mask()!=7) return fail("re-enable follow");
        for(int i=1;i<=6;++i) if(button(QString("audioTrack%1").arg(i))->isChecked()!=(i<=3)) return fail("mask");
        dialog->close();
        if(!click("audioTakeToggle")) return fail("main start");
        config_set_uint(cfg,"AdvOut","RecTracks",4);
        delay=1800; break;
    }
    case 2:{
        if(mask()!=7 || button("audioFollow")->isEnabled() || button("audioCopy")->isEnabled()) return fail("recording changed");
        config_set_uint(cfg,"AdvOut","RecTracks",7);
        if(!button("audioTakeToggle")->text().contains("停止")) return fail("not recording");
        auto frame=button("audioTakeToggle")->parentWidget();
        frame->grab().save(dest+"/active.png");
        if(!click("audioTakeToggle") || !click("audioTakeSettings")) return fail("main stop");
        break;
    }
    case 3:{
        if(!choose("mp3-128") || !manual(false)) return fail("mp3");
        dialog->grab().save(dest+"/locked.png");
        if(!click("audioTakeAction")) return fail("dialog start");
        delay=1700; break;
    }
    case 4:{
        if(!manual(false) || combo()->isEnabled()) return fail("locked");
        if(!click("audioTakeAction")) return fail("stop");
        static int index=0;
        const QStringList extra={"mp3-96","mp3-160","mp3-192","mp3-256","mp3-320","wav-16","flac-16","flac-24"};
        if(!index && (!click("audioFollow") || !manual(true) || !click("quick1"))) return fail("unlock");
        if(index<extra.size()){
            if(!choose(extra[index++]) || mask()!=1 || !click("audioTakeAction")) return fail("extra encoding");
            --step; delay=1650; break;
        }
        auto storage=host->findChild<QComboBox*>("audioStorage");
        if(!storage || !storage->isEnabled()) return fail("storage unavailable");
        static int joined=0;
        const QStringList multi={"mka-mp3-192","mp4-192","wav-24","flac-24","mka-flac-16","mp3-192"};
        if(joined<multi.size()){
            if(!joined){
                if(!click("quick3") || !click("independentMix") || !choose("mp3-192")) return fail("OBS mode");
                storage->setCurrentIndex(1);
                if(combo()->currentData()!="mka-mp3-192" || combo()->findData("mp3-192")>=0)
                    return fail("MP3 mapping");
                dialog->grab().save(dest+"/multi.png");
            }
            if(joined==4 && !click("audioTrack1")) return fail("sparse");
            if(joined==5) storage->setCurrentIndex(2);
            if(!choose(multi[joined++]) || !click("audioTakeAction") || storage->isEnabled())
                return fail("single file");
            --step; delay=1730;break;
        }
        storage->setCurrentIndex(0);
        if(!click("independentMix") || !choose("wav-24") || !click("quick3")) return fail("wav");
        for(int i:{1,3}) if(!click(QString("audioTrack%1").arg(i))) return fail("toggle off");
        if(!click("audioTrack2") || button("audioTakeToggle")->isEnabled()) return fail("empty mask");
        for(int i=1;i<=6;++i) if(!click(QString("quick%1").arg(i)) || mask()!=((1u<<i)-1)) return fail("quick select");
        if(button("audioFollow")->isChecked() || config_get_uint(cfg,"AdvOut","RecTracks")!=7) return fail("manual isolation");
        static bool edited=false;
        QTimer::singleShot(250,host,[]{
            auto d=host->findChild<QDialog*>("audioRouteDialog");
            if(!d) return;
            auto gain=d->findChild<QDoubleSpinBox*>("gain1");
            if(!gain || !button("route1_2") || !button("route1_2")->isChecked()){d->reject();return;}
            gain->setValue(-6);
            for(auto name:{"route1_2","route1_4","route1_6","route2_2","route2_5","route2_6"})
                if(!click(name)){d->reject();return;}
            d->grab().save(dest+"/advanced.png");
            edited=click("applyRoutes");
        });
        if(!click("audioAdvanced") || !edited) return fail("private mixer");
        for(auto &r:currentInputs())
            if(r.db!=0 || r.tracks!=(r.name=="Tone1"?3u:5u)) return fail("OBS source changed");
        storage->setCurrentIndex(1);
        if(combo()->findData("flac-24")>=0 || !choose("mka-flac-24") || !click("audioTakeAction")) return fail("six FLAC");
        delay=1790;break;
    }
    case 5:{
        static int idx=0;
        if(!click("audioTakeAction")) return fail("six stop");
        const QStringList more={"wav-16","mka-mp3-128","mp4-128"};
        if(idx<more.size()){
            if(!choose(more[idx++]) || !click("audioTakeAction")) return fail("six joined");
            --step;delay=1740;break;
        }
        host->findChild<QComboBox*>("audioStorage")->setCurrentIndex(0);
        if(!choose("wav-24")) return fail("return to separate");
        for(size_t i=0;i<3;++i) if(!audio_output_connect(obs_get_audio(),i,nullptr,probe,nullptr)) return fail("probe");
        dialog->close();
        if(!click("audioTakeToggle")) return fail("six start");
        delay=5550; break;
    }
    default:
        for(size_t i=0;i<3;++i){
            audio_output_disconnect(obs_get_audio(),i,probe,nullptr);
            if(frames[i]!=48000) return fail("probe incomplete");
        }
        {
            QFile f(dest+"/original.raw");
            if(!f.open(QIODevice::WriteOnly)) return fail("probe file");
            f.write(reinterpret_cast<char*>(original),sizeof(original));
        }
        blog(300,"[test] Mouse checks passed");
        host->close(); return;
    }
    QTimer::singleShot(delay,host,test);
}
static void frontend(int event,void*){
    if(event!=26 || !qEnvironmentVariableIsSet("AUDIO_TAKE_TEST_DIR")) return;
    dest=qEnvironmentVariable("AUDIO_TAKE_TEST_DIR");
    host=static_cast<QWidget*>(obs_frontend_get_main_window());
    QTimer::singleShot(1200,host,test);
}
#define API extern "C" __declspec(dllexport)
API void obs_module_set_pointer(void *){}
API uint32_t obs_module_ver(){return 0x1f010002;}
API bool obs_module_load(){obs_frontend_add_event_callback(frontend,nullptr);return true;}
