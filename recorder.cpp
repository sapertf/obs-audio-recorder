#include "capture.hpp"
#include "routing.hpp"
#include <QCheckBox>
#include <QDesktopServices>
#include <QDialog>
#include <QDir>
#include <QFileDialog>
#include <QGroupBox>
#include <QLabel>
#include <QLineEdit>
#include <QMessageBox>
#include <QPointer>
#include <QPushButton>
#include <QComboBox>
#include <QStandardPaths>
#include <QTimer>
#include <QUrl>
#include <QVBoxLayout>
#include <QScopedValueRollback>

extern "C" {
void obs_frontend_add_tools_menu_item(const char *,void(*)(void*),void *);
void obs_frontend_add_event_callback(void(*)(int,void*),void *);
void *obs_frontend_get_main_window();
void *obs_frontend_get_profile_config();
const char *config_get_string(void *,const char *,const char *);
uint64_t config_get_uint(void *,const char *,const char *);
size_t obs_hotkey_register_frontend(const char *,const char *,void(*)(void*,size_t,void*,bool),void *);
void obs_hotkey_unregister(size_t);
char *obs_module_get_config_path(void *, const char *);
void bfree(void *);
}

static void *module;
static size_t shortcut=SIZE_MAX;
static std::atomic<bool> requested{false};
static QPointer<QDialog> panel;
static QPointer<QPushButton> mainButton,gear;
static QPointer<QHBoxLayout> row;
static QPushButton *action;
static QCheckBox *checks[6];
static QCheckBox *follow;
static QCheckBox *independent;
static QPushButton *advanced,*quick[6];
static QString routingFile;
static QPushButton *copyOnce;
static unsigned manualMask=7;
static QComboBox *preset,*storage;
static QLabel *estimate;
static constexpr Encoding formats[]={
    {Codec::MP3,96},{Codec::MP3,128},{Codec::MP3,160},{Codec::MP3,192},{Codec::MP3,256},{Codec::MP3,320},
    {Codec::WAV,16},{Codec::WAV,24},{Codec::FLAC,16},{Codec::FLAC,24},
    {Codec::MP3,96,true},{Codec::MP3,128,true},{Codec::MP3,160,true},{Codec::MP3,192,true},
    {Codec::MP3,256,true},{Codec::MP3,320,true},{Codec::FLAC,16,true},{Codec::FLAC,24,true},
    {Codec::AAC,96},{Codec::AAC,128},{Codec::AAC,160},{Codec::AAC,192},{Codec::AAC,256},{Codec::AAC,320}
};
static Storage mode(){return Storage(storage->currentIndex());}
static Encoding encoding(){return formats[preset->currentData(Qt::UserRole+1).toInt()];}
static QLineEdit *directory;
static QLabel *status,*detail;
static QPushButton *browse;
static std::unique_ptr<Session> session;
static std::unique_ptr<PrivateMix> mixer;
static wstring ini;
static bool busy=false;

// Mirror OBS 31.1.2 AdvancedOutput::SetupRecording / SimpleOutput::UpdateRecording.
// Read the active profile at point of use. Never write to the OBS configuration.
static unsigned recordingMask(){
    auto cfg=obs_frontend_get_profile_config();
    if(!cfg) return 0;
    auto matches=[&](const char *section,const char *key,const char *value){
        const char *s=config_get_string(cfg,section,key);
        return s && _stricmp(s,value)==0;
    };
    if(matches("Output","Mode","Advanced")){
        if(matches("AdvOut","RecType","FFmpeg"))
            return unsigned(config_get_uint(cfg,"AdvOut","FFAudioMixes")&63);
        bool flv=matches("AdvOut","RecFormat2","flv");
        auto n=config_get_uint(cfg,"AdvOut",flv?"FLVTrack":"RecTracks");
        if(!n) n=config_get_uint(cfg,"AdvOut","TrackIndex");
        if(flv) return n && n<=6 ? 1u<<(n-1) : 0;
        return unsigned(n&63);
    }
    if(matches("SimpleOutput","RecQuality","Stream") ||
        (matches("SimpleOutput","RecFormat2","flv") && !matches("SimpleOutput","RecQuality","Lossless"))) return 1;
    return unsigned(config_get_uint(cfg,"SimpleOutput","RecTracks")&63);
}
static void applyMask(unsigned mask){
    for(unsigned i=0;i<6;++i) checks[i]->setChecked((mask&(1u<<i))!=0);
}
static void refreshTracks();
static void showPanel(void* =nullptr) {
    if(!panel) return;
    refreshTracks();
    panel->showNormal(); panel->raise(); panel->activateWindow();
}
static unsigned selected(){
    unsigned mask=0;
    for(unsigned i=0;i<6;++i) if(checks[i]->isChecked()) mask|=1u<<i;
    return mask;
}
static QString trackList(unsigned mask){
    QStringList ids;
    for(int i=0;i<6;++i) if(mask&(1<<i)) ids<<QString::number(i+1);
    return ids.join("、");
}
static unsigned countTracks(){
    unsigned n=0;
    for(auto box:checks) if(box->isChecked()) ++n;
    return n;
}
static void refreshFormats(QString key){
    const QSignalBlocker lock(preset);
    const bool multi=mode()==Storage::Multi;
    const bool many=countTracks()>4;
    if(multi && (key.startsWith("mp3-") || (many && key.startsWith("flac-"))))
        key="mka-"+key;
    preset->clear();
    for(const auto &enc:formats){
        if(multi && !enc.container() && (enc.codec==Codec::MP3 || (many && enc.codec==Codec::FLAC))) continue;
        auto ext=QString::fromWCharArray(enc.extension());
        auto id=enc.mka?(enc.codec==Codec::MP3?"mka-mp3":"mka-flac"):ext;
        auto label=enc.mka?(enc.codec==Codec::MP3?"MKA / MP3":"MKA / FLAC"):
                   enc.codec==Codec::AAC?QString("MP4 / AAC"):ext.toUpper();
        auto unit=enc.lossy()?"kbps":enc.codec==Codec::WAV?"bit PCM":"bit 無損";
        preset->addItem(QString("%1  ·  %2 %3").arg(label).arg(enc.quality).arg(unit),
                        id+"-"+QString::number(enc.quality));
        preset->setItemData(preset->count()-1,int(&enc-formats),Qt::UserRole+1);
    }
    int idx=preset->findData(key);
    preset->setCurrentIndex(idx>=0?idx:preset->findData(multi?"mka-mp3-192":"mp3-192"));
}
static void updateFormats(){
    auto key=preset->currentData().toString();
    if(mode()!=Storage::Multi && key.startsWith("mka-")) key=key.mid(4);
    refreshFormats(key);
}
static QString summary(){
    return QString("第 %1 軌  ·  %2  ·  %3").arg(trackList(selected()),storage->currentText(),preset->currentText());
}
static void load(){
    char *path=obs_module_get_config_path(module,"settings.ini");
    if(path){
        ini=fs::absolute(fs::u8path(path)).wstring(); bfree(path);
        std::error_code ec;
        fs::create_directories(fs::path(ini).parent_path(),ec);
        HANDLE h=CreateFileW(ini.c_str(),GENERIC_WRITE,0,nullptr,CREATE_NEW,0,nullptr);
        if(h!=INVALID_HANDLE_VALUE){
            DWORD n; WriteFile(h,"\xff\xfe",2,&n,nullptr); CloseHandle(h);
        }
    }
    wchar_t dir[32768]{};
    GetPrivateProfileStringW(L"Audio",L"Directory",L"",dir,32768,ini.c_str());
    QString base=QStandardPaths::writableLocation(QStandardPaths::MusicLocation);
    directory->setText(QDir::toNativeSeparators(dir[0]?QString::fromWCharArray(dir):base+"/OBS Audio"));
    unsigned old=GetPrivateProfileIntW(L"Audio",L"Track",0,ini.c_str());
    unsigned mask=GetPrivateProfileIntW(L"Audio",L"Tracks",old>0 && old<=6 ? 1u<<(old-1):7u,ini.c_str())&63;
    if(!mask) mask=7;
    manualMask=mask;
    routingFile=QString::fromStdWString((fs::path(ini).parent_path()/L"routing.ini").wstring());
    independent->setChecked(GetPrivateProfileIntW(L"Audio",L"Independent",1,ini.c_str())!=0);
    unsigned video=recordingMask();
    follow->setChecked(GetPrivateProfileIntW(L"Audio",L"FollowRecording",video==mask,ini.c_str())!=0);
    applyMask(follow->isChecked()?video:manualMask);
    wchar_t stored[32]{};
    const wchar_t *legacy=GetPrivateProfileIntW(L"Audio",L"MP3",1,ini.c_str())?L"mp3-320":L"wav-24";
    GetPrivateProfileStringW(L"Audio",L"Encoding",legacy,stored,32,ini.c_str());
    auto layoutId=GetPrivateProfileIntW(L"Audio",L"Storage",0,ini.c_str());
    storage->setCurrentIndex(layoutId<=2?int(layoutId):0);
    refreshFormats(QString::fromWCharArray(stored));
}
static void save(){
    if(ini.empty()) return;
    if(!follow->isChecked() && selected()) manualMask=selected();
    if(!WritePrivateProfileStringW(L"Audio",L"Tracks",std::to_wstring(manualMask).c_str(),ini.c_str()) ||
       !WritePrivateProfileStringW(L"Audio",L"FollowRecording",follow->isChecked()?L"1":L"0",ini.c_str()) ||
       !WritePrivateProfileStringW(L"Audio",L"Independent",independent->isChecked()?L"1":L"0",ini.c_str()) ||
       !WritePrivateProfileStringW(L"Audio",L"Storage",std::to_wstring(storage->currentIndex()).c_str(),ini.c_str()) ||
       !WritePrivateProfileStringW(L"Audio",L"Encoding",preset->currentData().toString().toStdWString().c_str(),ini.c_str()) ||
       !WritePrivateProfileStringW(L"Audio",L"MP3",encoding().codec==Codec::MP3?L"1":L"0",ini.c_str()) ||
       !WritePrivateProfileStringW(L"Audio",L"Directory",directory->text().toStdWString().c_str(),ini.c_str()))
        status->setText("無法儲存偏好設定，請檢查寫入權限。");
}
static void controls(){
    bool active=bool(session);
    follow->setEnabled(!active);
    const bool manual=!active && !follow->isChecked();
    copyOnce->setEnabled(manual);
    independent->setEnabled(!active);
    advanced->setEnabled(!active);
    for(unsigned i=0;i<6;++i){
        quick[i]->setEnabled(manual);
        quick[i]->setChecked(selected()==((1u<<(i+1))-1));
    }
    for(auto box:checks) box->setEnabled(manual);
    browse->setEnabled(!active);
    preset->setEnabled(!active);
    storage->setEnabled(!active);
    const auto enc=encoding();
    auto audio=obs_get_audio();
    if(enc.codec==Codec::FLAC) estimate->setText("無損壓縮，大小依內容而定");
    else if(enc.codec==Codec::WAV && !audio) estimate->setText("未壓縮立體聲");
    else {
        double kbps=enc.lossy()?double(enc.quality):audio_output_get_sample_rate(audio)*enc.quality*2./1000.;
        estimate->setText(QString("共約 %1 MB／小時").arg(kbps*.45*(mode()==Storage::Mix?1:countTracks()),0,'f',1));
    }
    action->setEnabled(selected()!=0);
    action->setText(active?"停止並儲存":"開始錄音");
    if(mainButton){
        mainButton->setText(active?"停止錄音  00:00":"開始錄音");
        mainButton->setEnabled(selected()!=0);
        mainButton->setToolTip(selected()?summary()+"\n"+directory->text():"請在錄音設定選取音軌");
        mainButton->setStyleSheet(active?"QPushButton { background-color: #ae3040; color: white; } QPushButton:hover { background-color: #c54051; }":"");
    }
    if(gear) gear->setToolTip("錄音設定\n"+summary());
}
static void changed(){
    if(mode()==Storage::Multi && (preset->findData("flac-16")>=0)!=(countTracks()<=4))
        updateFormats();
    controls();
    status->setText(selected()?summary():(follow->isChecked()?"無法取得錄影音軌，請手動選取。":"請至少選取一條音軌"));
    if(independent->isChecked()){
        auto routes=readRoutes(routingFile);
        auto empty=selected() & ~assigned(routes);
        detail->setText(empty?QString("第 %1 軌尚未分配來源。請開啟「錄音專用進階設定」。").arg(trackList(empty)):
            QString("獨立混音，%1 個來源。").arg(routes.size()));
    }else detail->setText("直接錄下 OBS 各音軌的混音，使用 OBS 的音量和來源分配。");
    if(selected()){
        const auto enc=encoding();
        QString hint;
        if(mode()==Storage::Mix) hint="所選音軌等比例平均，合併後無法拆軌。";
        else if(mode()==Storage::Multi){
            hint=enc.container()?QString("一個檔案，%1 條獨立立體聲音軌。").arg(countTracks()):
                QString("按軌號排列，共 %1 聲道，每兩聲道一組。").arg(2*countTracks());
            if(countTracks()>4 && enc.codec==Codec::FLAC) hint+="超過四軌使用 MKA。";
        }else hint=QString("每軌一檔，共 %1 個檔案。").arg(countTracks());
        detail->setText(hint+" "+detail->text());
    }
    save();
}
static void refreshTracks(){
    if(session || !panel || !follow->isChecked()) return;
    auto mask=recordingMask();
    if(mask!=selected()){applyMask(mask); changed();}
}
static QString clockText(qulonglong seconds){
    auto value=QString("%1:%2").arg(seconds/60%60,2,10,QChar('0')).arg(seconds%60,2,10,QChar('0'));
    return seconds>=3600?QString::number(seconds/3600)+":"+value:value;
}
static void finish(bool notify=true){
    if(!session) return;
    mixer.reset();
    auto result=std::move(session);
    result->stop();
    unsigned silent=0;
    bool error=result->failed;
    auto &first=result->tracks.front();
    for(auto &t:result->tracks){
        if(!t->heard) silent|=1u<<t->track;
        if(t->failed || !t->frames || t->frames.load()!=first->frames.load()) error=true;
        blog(300,"[audio-take] Stopped T%zu: %llu frames, signal=%d",t->track+1,t->frames.load(),int(t->heard.load()));
    }
    if(!panel) return;
    controls();
    auto elapsed=clockText(first->frames.load()/first->rate);
    status->setText(error?QString("錄音中斷，請檢查儲存空間和音訊設定。"):
        QString("已儲存 %1 個檔案  ·  %2").arg(result->files.size()).arg(elapsed));
    detail->setText(silent?QString("第 %1 軌全程無訊號，請檢查靜音和音軌。").arg(trackList(silent)):
        QString::fromStdWString(result->files.front()->path.filename().wstring()));
    if(notify && (error || silent)) showPanel();
}
static void toggle(){
    if(!panel || busy) return;
    QScopedValueRollback<bool> guard(busy,true);
    if(session){finish();return;}
    refreshTracks();
    if(!selected()){showPanel();return;}
    try {
        save();
        bool custom=independent->isChecked();
        auto routes=custom?readRoutes(routingFile):std::vector<SourceRoute>{};
        if(custom && !(assigned(routes)&selected())){
            showPanel(); status->setText("無法開始錄音，所選音軌尚未分配任何啟用中的來源。");
            detail->setText("請在「錄音專用進階設定」勾選來源要送往的音軌。"); return;
        }
        auto s=std::make_unique<Session>();
        if(auto err=s->start(directory->text().toStdWString(),selected(),encoding(),custom,mode())){
            s.reset(); showPanel();
            QMessageBox::warning(panel,"無法開始錄音",QString::fromWCharArray(err)); return;
        }
        if(custom){
            auto engine=std::make_unique<PrivateMix>(*s);
            if(!engine->begin(routes)){
                showPanel(); status->setText("來源已變更，請重新檢查錄音設定。");return;
            }
            mixer=std::move(engine);
        }
        session=std::move(s);
        controls();
        status->setText("錄音中  00:00");
        detail->setText(summary());
        blog(300,"[audio-take] Started: mask=%u, %s, independent=%d",selected(),preset->currentData().toString().toUtf8().constData(),int(custom));
    } catch(...){
        finish(false); showPanel();
        QMessageBox::warning(panel,"錄音失敗","請檢查儲存位置及可用記憶體。");
    }
}
static void tick(){
    if(requested.exchange(false)) toggle();
    static unsigned ticks=0;
    if(!session && ++ticks%5==0 && !busy) refreshTracks();
    if(!session || !panel) return;
    auto &first=session->tracks.front();
    QStringList levels;
    for(auto &t:session->tracks){
        if(t->failed || t->audio!=obs_get_audio()) session->failed=true;
        float peak=t->peak.exchange(0);
        levels<<QString("T%1  %2").arg(t->track+1).arg(peak>0.00001f?QString::number(20*std::log10(peak),'f',0)+" dB":"—");
    }
    if(session->failed){finish();return;}
    auto time=clockText(first->frames.load()/first->rate);
    if(mainButton) mainButton->setText("停止錄音  "+time);
    status->setText("錄音中  "+time+"  ·  "+summary());
    detail->setText(levels.join("     "));
}
static void setup(QWidget *parent){
    panel=new QDialog(parent);
    panel->setObjectName("audioTakePanel");
    panel->setWindowTitle("純音訊錄製");
    panel->setMinimumWidth(475);
    auto layout=new QVBoxLayout(panel);
    layout->setContentsMargins(18,18,18,18); layout->setSpacing(14);
    auto tracks=new QGroupBox("錄音音軌",panel);
    auto grid=new QGridLayout(tracks);
    auto modes=new QHBoxLayout;
    follow=new QCheckBox("跟隨 OBS 錄影選軌",tracks);
    follow->setObjectName("audioFollow");
    follow->setToolTip("跟隨時會鎖定選軌。取消勾選後可複製設定或手動選軌。");
    copyOnce=new QPushButton("複製錄影音軌設定",tracks);
    copyOnce->setObjectName("audioCopy");
    copyOnce->setToolTip("只複製一次 OBS 錄影勾選的音軌，不改變獨立混音。");
    modes->addWidget(follow,1); modes->addWidget(copyOnce);
    grid->addLayout(modes,0,0,1,3);
    auto counts=new QHBoxLayout;
    counts->addWidget(new QLabel("快速選擇軌數",tracks));
    for(int i=0;i<6;++i){
        auto b=quick[i]=new QPushButton(QString::number(i+1),tracks);
        b->setObjectName(QString("quick%1").arg(i+1));
        b->setToolTip(QString("輸出前 %1 軌，保留各來源分配").arg(i+1));
        b->setCheckable(true);
        b->setMinimumWidth(32);
        b->setSizePolicy(QSizePolicy::Ignored,QSizePolicy::Fixed);
        b->setStyleSheet("QPushButton:checked:enabled { background-color: #2758ac; color:white; }"
                         "QPushButton:checked:disabled { border: 1px solid #7588a3; }");
        counts->addWidget(b,1);
        QObject::connect(b,&QPushButton::clicked,panel,[i]{
            follow->setChecked(false); applyMask((1u<<(i+1))-1); changed();
        });
    }
    grid->addLayout(counts,1,0,1,3);
    for(int i=0;i<6;++i){
        checks[i]=new QCheckBox(QString("第 %1 軌").arg(i+1),tracks);
        checks[i]->setObjectName(QString("audioTrack%1").arg(i+1));
        grid->addWidget(checks[i],2+i/3,i%3);
    }
    advanced=new QPushButton("錄音專用進階設定…",tracks);
    advanced->setObjectName("audioAdvanced");
    auto routing=new QHBoxLayout;
    independent=new QCheckBox("使用獨立混音",tracks);
    independent->setObjectName("independentMix");
    independent->setToolTip("取消勾選會直接使用 OBS 的混音，錄音專用設定會保留。");
    routing->addWidget(independent,1);
    routing->addWidget(advanced);
    grid->addLayout(routing,4,0,1,3);
    QObject::connect(independent,&QCheckBox::clicked,panel,changed);
    QObject::connect(advanced,&QPushButton::clicked,panel,[]{
        QScopedValueRollback<bool> guard(busy,true);
        if(editRoutes(panel,routingFile,selected())){
            independent->setChecked(true); changed();
        }
    });
    layout->addWidget(tracks);
    auto format=new QGroupBox("檔案格式",panel);
    auto formatRow=new QGridLayout(format);
    storage=new QComboBox(format);
    storage->setObjectName("audioStorage");
    storage->setAccessibleName("儲存方式");
    storage->addItems({"每軌一檔","單檔多軌","合併混音"});
    formatRow->addWidget(new QLabel("儲存方式",format),0,0);
    formatRow->addWidget(storage,0,1);
    formatRow->addWidget(new QLabel("格式與音質",format),1,0);
    preset=new QComboBox(format);
    preset->setObjectName("audioEncoding");
    preset->setAccessibleName("檔案格式與音質");
    preset->setMaxVisibleItems(10);
    estimate=new QLabel(format);
    formatRow->addWidget(preset,1,1);
    formatRow->addWidget(estimate,0,2,2,1);
    formatRow->setColumnStretch(1,1);
    layout->addWidget(format);
    auto dirBox=new QGroupBox("儲存位置",panel);
    auto pathRow=new QHBoxLayout(dirBox);
    directory=new QLineEdit(dirBox); directory->setReadOnly(true);
    browse=new QPushButton("選擇…",dirBox);
    pathRow->addWidget(directory); pathRow->addWidget(browse); layout->addWidget(dirBox);
    status=new QLabel(panel); detail=new QLabel(panel);
    detail->setWordWrap(true); detail->setMinimumHeight(36);
    layout->addWidget(status); layout->addWidget(detail);
    auto actions=new QHBoxLayout;
    action=new QPushButton("開始錄音",panel);
    action->setObjectName("audioTakeAction");
    auto open=new QPushButton("開啟資料夾",panel);
    actions->addWidget(action,1); actions->addWidget(open,1);
    layout->addLayout(actions);
    for(auto b:panel->findChildren<QPushButton*>()) b->setAutoDefault(false);
    load();
    QObject::connect(follow,&QCheckBox::clicked,panel,[](bool enabled){
        applyMask(enabled?recordingMask():manualMask); changed();
    });
    QObject::connect(copyOnce,&QPushButton::clicked,panel,[]{
        auto mask=recordingMask();
        if(!mask){status->setText("無法取得錄影音軌，已保留原設定。");return;}
        follow->setChecked(false); applyMask(mask); changed();
        detail->setText("已複製錄影音軌。之後可獨立選擇錄音音軌。");
    });
    for(auto box:checks) QObject::connect(box,&QCheckBox::clicked,panel,[]{
        follow->setChecked(false); changed();
    });
    QObject::connect(storage,&QComboBox::currentIndexChanged,panel,[]{updateFormats();changed();});
    QObject::connect(preset,&QComboBox::currentIndexChanged,panel,changed);
    QObject::connect(browse,&QPushButton::clicked,panel,[]{
        QScopedValueRollback<bool> guard(busy,true);
        QString path=QFileDialog::getExistingDirectory(panel,"選擇錄音資料夾",directory->text());
        if(!path.isEmpty() && panel){directory->setText(QDir::toNativeSeparators(path)); changed();}
    });
    QObject::connect(open,&QPushButton::clicked,panel,[]{
        auto path=directory->text();
        if(!QDir().mkpath(path) || !QDesktopServices::openUrl(QUrl::fromLocalFile(path)))
            QMessageBox::warning(panel,"純音訊錄製","無法開啟資料夾。");
    });
    QObject::connect(action,&QPushButton::clicked,panel,toggle);
    auto timer=new QTimer(panel);
    QObject::connect(timer,&QTimer::timeout,panel,tick);
    timer->start(150);
    auto frame=parent->findChild<QWidget*>("controlsFrame");
    auto column=frame?frame->findChild<QVBoxLayout*>("buttonsVLayout"):nullptr;
    auto video=frame?frame->findChild<QHBoxLayout*>("recordingLayout"):nullptr;
    int idx=column && video ? column->indexOf(video):-1;
    if(idx>=0){
        row=new QHBoxLayout;
        row->setSpacing(2);
        mainButton=new QPushButton("開始錄音",frame);
        mainButton->setObjectName("audioTakeToggle");
        mainButton->setSizePolicy(QSizePolicy::MinimumExpanding,QSizePolicy::Fixed);
        gear=new QPushButton(frame); gear->setObjectName("audioTakeSettings");
        gear->setAccessibleName("錄音設定");
        gear->setIcon(QIcon(":/settings/images/settings/general.svg"));
        gear->setProperty("class","icon-gear");
        if(gear->icon().isNull()) gear->setText("設定");
        row->addWidget(mainButton,1); row->addWidget(gear);
        column->insertLayout(idx+1,row);
        QObject::connect(mainButton,&QPushButton::clicked,panel,toggle);
        QObject::connect(gear,&QPushButton::clicked,panel,[]{ showPanel(); });
        blog(300,"[audio-take] Main controls ready: video=%d audio=%d",idx,column->indexOf(row));
    }else blog(200,"[audio-take] Controls unavailable; use Tools");
    changed();
    blog(300,"[audio-take] Ready v6.2, track mask=%u, video=%u, follow=%d, manual=%d, independent=%d, sources=%zu, encoding=%s",
         selected(),recordingMask(),int(follow->isChecked()),int(quick[0]->isEnabled()),int(independent->isChecked()),
         currentInputs().size(),preset->currentData().toString().toUtf8().constData());
}
static void hotkey(void*,size_t,void*,bool pressed){ if(pressed) requested=true; }
static void cleanup(){
    if(shortcut!=SIZE_MAX){obs_hotkey_unregister(shortcut); shortcut=SIZE_MAX;}
    finish(false);
    delete mainButton.data(); delete gear.data(); delete row.data(); delete panel.data();
}
static void frontend(int event,void*){
    if(event==26 && !panel){
        auto parent=static_cast<QWidget*>(obs_frontend_get_main_window());
        if(parent) setup(parent);
    }
    if(event==35) finish(false);
    if(event==17) cleanup();
}
#define API extern "C" __declspec(dllexport)
API void obs_module_set_pointer(void *m){module=m;}
API uint32_t obs_module_ver(){return 0x1f010002;}
API const char *obs_module_name(){return "obs-audio-recorder";}
API const char *obs_module_description(){return "純音訊錄製 MP3 / WAV / FLAC";}
API bool obs_module_load(){
    obs_frontend_add_tools_menu_item("純音訊錄製…",showPanel,nullptr);
    obs_frontend_add_event_callback(frontend,nullptr);
    shortcut=obs_hotkey_register_frontend("AudioTake.Toggle","純音訊錄製：開始／停止",hotkey,nullptr);
    return true;
}
API void obs_module_unload(){cleanup();}
