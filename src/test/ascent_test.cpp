// SPDX-License-Identifier: Apache-2.0
#include "ascentprotocol.h"
#include "openhdprovisioning.h"
#include <QCoreApplication>
#include <QFile>
#include <QtEndian>
#include <QDebug>
#include <QCryptographicHash>
using namespace Ascent;
#define CHECK(x) do { if (!(x)) qFatal("Failed at line %d: %s",__LINE__,#x); } while (0)
static void put(QByteArray &b,int i,quint32 x) { qToLittleEndian(x,b.data()+i); }
static void seal(QByteArray &b) { put(b,112,openhd_provisioning::crc32(b.constData()+128,b.size()-128)); }
static QByteArray sample() {
    QByteArray b(128+5*1024,0);
    b.replace(0,3,"ASW");
    b[4]=3;
    put(b,8,18); put(b,12,21); put(b,16,10);
    for (int i=0;i<5;++i) {
        put(b,20+12*i,0x10100+i+(i>=3));
        const quint32 limits[] = {0x80000,0x80000,0x300000,0xf00000,0xf00000};
        put(b,24+12*i,limits[i]);
        put(b,28+12*i,128+1024*i);
        if (i>=3) b.replace(128+1024*i,4,"UBI#");
    }
    put(b,116,b.size());
    seal(b);
    return b;
}
static bool rejects(const std::function<void()> &op) {
    try { op(); } catch (const QString &) { return true; }
    return false;
}
struct Fake : Link {
    QByteArray data, uploaded;
    int boots=0, ends=0, starts=0, polls=0;
    bool revisionChange=false, changedSerial=false;
    bool lostEnd=false, badControl=false, badAck=false, wrongClean=false, wrongFinal=false, failInstall=false;
    void pause(int) override {}
    void reconnect(int) override { ++boots; }
    QByteArray request(quint32 cmd,const QByteArray &p,int) override {
        if (cmd==60) {
            QByteArray b(300,0);
            put(b,0,lostEnd ? 0 : 65536);
            auto add=[&](int i,QByteArray s) { b.replace(i,s.size(),s); };
            add(36,boots==1 ? "Ascent" : "Ascent_lite_plus");
            const bool updated = boots==2 && revisionChange;
            add(104,updated ? "Ascent_H_Sky_18_21_10" : "Ascent_H_Sky_18_21_17");
            add(168,updated && changedSerial ? "OTHER" : "TEST");
            add(200, updated ? "FPV-Ascent-Sky-472-V1.2-1.1" : boots==1 ? (wrongClean ? "VRX" : "FPV-Edu-Sky-V0.0-0.0") : "FPV-Ascent-Sky-472-V1.3-1.1");
            add(236,boots==2 && !wrongFinal ? "normal mode" : "OK");
            return b;
        }
        if (cmd==3) { CHECK(!boots && p.size()==32 && p.startsWith("clean")); return {}; }
        CHECK(boots==1);
        if (cmd==114) { ++starts; return badControl ? QByteArray(68,1) : QByteArray(); }
        if (cmd==115) {
            CHECK(p.size()==328 && p.mid(72).startsWith("/tmp/pc/Ascent_H_Sky_18_21_17.img"));
            CHECK(p.left(32)==QCryptographicHash::hash(data,QCryptographicHash::Md5).toHex());
            return {};
        }
        if (cmd==116 || cmd==117) {
            if (cmd==117) { ++ends; CHECK(uploaded==data); if (lostEnd) throw Timeout{117}; }
            else uploaded+=p;
            QByteArray b(80,0);
            put(b,4,uploaded.size()+badAck); put(b,8,data.size());
            b.replace(16,2,"OK");
            return b;
        }
        CHECK(cmd==118 && ends==1);
        QByteArray b(72,0);
        put(b,0,++polls==1 ? 93 : 100);
        if (failInstall) put(b,4,0xffffffff);
        return b;
    }
    void run() {
        auto u=probe(*this);
        int progress=0;
        install(*this,u,data,[&](int n,QString){ CHECK(n>=progress); progress=n; });
        CHECK(progress==100 && boots==2 && ends==1 && starts==1);
    }
};
static QByteArray readFile(const QString &path) {
    QFile f(path); CHECK(f.open(QIODevice::ReadOnly)); return f.readAll();
}
int main(int argc,char **argv) {
    QCoreApplication app(argc,argv);
    CHECK(isVrx(QUrl("file:///OpenHD-Ascent-VRX-Pro-5.10.198-ArtLink-caddx.img.xz")));
    CHECK(!isVrx(QUrl("file:///normal.img.xz")));
    CHECK(isAir(QUrl("file:///Ascent_H_Sky_18_21_10.img")));
    CHECK(!isAir(QUrl("file:///normal.img")));
    auto b=sample();
    validateImage(b);
    b[4]=5; CHECK(rejects([&]{validateImage(b);}));
    b=sample(); b[301]=1; CHECK(rejects([&]{validateImage(b);}));
    b=sample(); put(b,40,127); CHECK(rejects([&]{validateImage(b);}));
    auto packet=frame(60,4,"hello");
    put(packet,4,3292|(2u<<16)); put(packet,32,0);
    put(packet,32,openhd_provisioning::crc32(packet.constData(),packet.size()));
    QByteArray reply, buf="junk"+frame(60,1,{})+packet.left(38);
    CHECK(!takeReply(buf,60,4,reply));
    buf+=packet.mid(38);
    CHECK(takeReply(buf,60,4,reply) && reply=="hello" && buf.isEmpty());
    buf=packet; buf[38]=0; CHECK(rejects([&]{takeReply(buf,60,4,reply);}));
    Fake fake;
    fake.data=sample();
    fake.run();
    Fake lite; lite.data=sample(); lite.revisionChange=true; lite.run();
    Fake other; other.data=sample(); other.revisionChange=other.changedSerial=true;
    CHECK(rejects([&]{other.run();}) && other.ends==1);
    Fake lost; lost.data=sample(); lost.lostEnd=true; lost.run();
    Fake rejected; rejected.data=sample(); rejected.badControl=true;
    CHECK(rejects([&]{rejected.run();}) && rejected.uploaded.isEmpty());
    for (int i=0;i<4;i++) {
        Fake f; f.data=sample(); f.badAck=i==0; f.wrongClean=i==1;
        f.wrongFinal=i==2; f.failInstall=i==3;
        CHECK(rejects([&]{f.run();}));
        CHECK(f.ends==(i>=2 ? 1 : 0));
        if (i==1) CHECK(!f.starts);
    }
    if (argc==3) {
        Fake f; f.data=readFile(app.arguments()[1]); f.run();
        auto gpt=readFile(app.arguments()[2]);
        CHECK(validCardHeader(gpt));
        gpt[1025]=char(gpt[1025]^1);
        CHECK(!validCardHeader(gpt));
        qInfo()<<"Verified real VRX GPT and simulated USB transfer of"<<f.uploaded.size()<<"bytes";
    }
    qInfo()<<"Ascent tests passed";
}
