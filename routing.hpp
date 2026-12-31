#pragma once
#include "private_mix.hpp"
#include <QSettings>
#include <QDoubleSpinBox>
#include <QSpinBox>
#include <QScrollArea>
#include <QDialog>
#include <QDialogButtonBox>
#include <QGridLayout>
#include <QLabel>
#include <QPushButton>
#include <QCheckBox>
#include <QMessageBox>
#include <QScreen>

inline void writeRoute(QSettings &store,const SourceRoute &r){
    store.beginGroup(QString::fromStdString(r.uuid));
    store.setValue("name",QString::fromStdString(r.name));
    store.setValue("tracks",r.tracks);
    store.setValue("dB",r.db);
    store.setValue("mono",r.mono);
    store.setValue("pan",r.pan);
    store.setValue("offset",r.offset);
    store.endGroup();
}
inline std::vector<SourceRoute> readRoutes(const QString &file){
    auto list=currentInputs();
    QSettings store(file,QSettings::IniFormat);
    for(auto &r:list){
        auto key=QString::fromStdString(r.uuid);
        if(!store.contains(key+"/tracks")){
            writeRoute(store,r);
            continue;
        }
        store.beginGroup(key);
        r.tracks=store.value("tracks").toUInt()&63;
        r.db=std::clamp(store.value("dB",0).toDouble(),-96.,26.);
        r.mono=store.value("mono",false).toBool();
        r.pan=std::clamp(store.value("pan",0).toInt(),-100,100);
        r.offset=std::clamp(store.value("offset",0).toInt(),-1000,2000);
        store.endGroup();
    }
    return list;
}
inline unsigned assigned(const std::vector<SourceRoute> &list){
    unsigned result=0;
    for(auto &r:list) result|=r.tracks;
    return result;
}

struct RouteRow{
    QDoubleSpinBox *level;
    QCheckBox *mono;
    QSpinBox *pan,*offset;
    QCheckBox *outputs[6];
    void load(const SourceRoute &r){
        level->setValue(r.db); mono->setChecked(r.mono);
        pan->setValue(r.pan); offset->setValue(r.offset);
        for(int i=0;i<6;++i) outputs[i]->setChecked((r.tracks&(1u<<i))!=0);
    }
    void read(SourceRoute &r){
        r.db=level->value(); r.mono=mono->isChecked(); r.pan=pan->value(); r.offset=offset->value();
        r.tracks=0;
        for(int i=0;i<6;++i) if(outputs[i]->isChecked()) r.tracks|=1u<<i;
    }
};
inline bool editRoutes(QWidget *parent,const QString &file,unsigned mask){
    auto list=readRoutes(file);
    QDialog d(parent);
    d.setObjectName("audioRouteDialog");
    d.setWindowTitle("錄音專用進階音訊屬性");
    auto layout=new QVBoxLayout(&d);
    layout->setContentsMargins(18,18,18,18);
    layout->setSpacing(16);
    layout->addWidget(new QLabel("只調整純音訊錄製。沿用 OBS 的來源濾鏡和靜音狀態，不會改動錄影或直播。",&d));
    auto area=new QScrollArea(&d);
    area->setWidgetResizable(true);
    auto body=new QWidget;
    auto grid=new QGridLayout(body);
    grid->setVerticalSpacing(10);
    grid->setHorizontalSpacing(12);
    QStringList labels={"來源","OBS 狀態","錄音音量","單聲道","左右平衡","同步位移"};
    for(int i=0;i<6;++i) grid->addWidget(new QLabel(labels[i]),0,i);
    for(int i=0;i<6;++i){
        auto title=new QLabel(QString("軌 %1").arg(i+1));
        title->setEnabled(mask&(1u<<i));
        grid->addWidget(title,0,i+6,Qt::AlignCenter);
    }
    std::vector<RouteRow> rows(list.size());
    int n=0;
    for(auto &r:list){
        auto &ui=rows[n++];
        auto label=new QLabel;
        label->setTextFormat(Qt::PlainText);
        auto name=QString::fromStdString(r.name);
        label->setToolTip(name);
        label->setText(label->fontMetrics().elidedText(name,Qt::ElideRight,210));
        grid->addWidget(label,n,0);
        grid->addWidget(new QLabel(r.muted?"已靜音":"已啟用"),n,1);
        ui.level=new QDoubleSpinBox;
        ui.level->setRange(-96.,26.); ui.level->setDecimals(1); ui.level->setSingleStep(.5);
        ui.level->setSuffix(" dB"); ui.level->setSpecialValueText("靜音");
        ui.level->setObjectName(QString("gain%1").arg(n));
        grid->addWidget(ui.level,n,2);
        ui.mono=new QCheckBox;
        grid->addWidget(ui.mono,n,3,Qt::AlignCenter);
        ui.pan=new QSpinBox;
        ui.pan->setRange(-100,100); ui.pan->setSuffix(" %");
        ui.pan->setToolTip("負值偏左，正值偏右。0 保持來源原本的平衡。");
        grid->addWidget(ui.pan,n,4);
        ui.offset=new QSpinBox;
        ui.offset->setRange(-1000,2000); ui.offset->setSuffix(" ms");
        ui.offset->setToolTip("正值延後，負值提前。");
        grid->addWidget(ui.offset,n,5);
        for(int i=0;i<6;++i){
            auto b=ui.outputs[i]=new QCheckBox;
            b->setObjectName(QString("route%1_%2").arg(n).arg(i+1));
            b->setAccessibleName(name+QString(" 第 %1 軌").arg(i+1));
            grid->addWidget(b,n,6+i,Qt::AlignCenter);
        }
        ui.load(r);
    }
    if(list.empty()) grid->addWidget(new QLabel("目前沒有已啟用的音訊來源，請確認 OBS 的場景和音訊裝置。"),1,0,1,12);
    grid->setColumnStretch(0,1);
    grid->setRowStretch(n+2,1);
    area->setWidget(body);
    layout->addWidget(area);
    layout->addWidget(new QLabel("亮色軌號會輸出檔案。灰色軌號可以預先分配，回到錄音設定選取後才會輸出。",&d));
    auto buttons=new QDialogButtonBox(&d);
    auto reset=buttons->addButton("重新複製 OBS 的來源設定",QDialogButtonBox::ResetRole);
    auto apply=buttons->addButton("套用至錄音",QDialogButtonBox::AcceptRole);
    apply->setObjectName("applyRoutes");
    buttons->addButton("取消",QDialogButtonBox::RejectRole);
    QObject::connect(reset,&QPushButton::clicked,&d,[&]{
        auto obs=currentInputs();
        for(size_t i=0;i<list.size();++i)
            for(auto &r:obs) if(r.uuid==list[i].uuid) rows[i].load(r);
    });
    QObject::connect(buttons,&QDialogButtonBox::accepted,&d,&QDialog::accept);
    QObject::connect(buttons,&QDialogButtonBox::rejected,&d,&QDialog::reject);
    layout->addWidget(buttons);
    auto screen=parent->screen()->availableGeometry();
    d.resize(std::min(std::max(930,body->sizeHint().width()+72),screen.width()-32),
             std::min(std::max(280,body->sizeHint().height()+186),screen.height()-70));
    if(d.exec()!=QDialog::Accepted) return false;
    QSettings store(file,QSettings::IniFormat);
    for(size_t i=0;i<list.size();++i){
        rows[i].read(list[i]); writeRoute(store,list[i]);
    }
    store.sync();
    if(store.status()!=QSettings::NoError){
        QMessageBox::warning(parent,"無法儲存","請檢查外掛設定目錄是否可寫入。"); return false;
    }
    return true;
}
