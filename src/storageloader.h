#pragma once

#include <QByteArray>
#include <QString>

namespace StorageLoader {
struct Source {
    const char *model;
    int offset;
    int length;
    const char *sha256;

    bool nxp() const { return QByteArray(model) == "orqa"; }
    QString url() const {
        if (nxp()) return QStringLiteral("https://dl.cloudsmith.io/public/openhd/base/generic/download/orqa/ORQA_DTK-EVK_core-dev.zip");
        const QString board = QString::fromLatin1(model);
        const QString revision = board.endsWith("-nand") ? "2644b5e2f113e15220a9b0537b4e266eab5cab5e"
                                                        : "3a54d26ebd1224d099cb595faabdf2fca4229d86";
        return QStringLiteral("https://fra1.digitaloceanspaces.com/openhd-images/BaseImages/Pico/"
                              "luckfox-pico-%1/%2/openhd-base-luckfox-pico-%1-firmware.zip").arg(board, revision);
    }
};

// Only the ZIP local header and its compressed entry are requested. Pin the
// unpacked loader, so an updated or misdirected archive fails closed.
inline const Source *lookup(const QString &model)
{
    static const Source sources[] = {
        {"orqa", 0, 524288, "5c2d71196741e89e0eec8e6110c3969ccb739857d71f7b03f44db56d2413b005"},
        {"mini-nand", 15820541, 207699, "b766fa5bfc1572a70a94d1cdf1db7a283020440b078e41b4bc3028035efbc4f0"},
        {"pro-max-nand", 15820931, 207702, "dd37840053ffa8c95f1c11520acbf6dc0c3af3d21885c4c40502489d5de6fc7b"},
        {"ultra", 92963897, 207689, "fa320aeb552066e52c6f4e1be2ce7469acfe454b90ec6dc4dbd650e22e72d6b7"},
        {"ultra-w", 94758447, 207694, "6aa131f6acf60cb797ca9ac0803165df5423921645ce6abdd74ec30a720d4180"},
        {"zero", 94673609, 207693, "97172e1a17277e721f4bba57a47b54f91caff5dbb747e7aca104a8bd52d7f3c5"}
    };
    for (const auto &source : sources)
        if (model == source.model) return &source;
    return nullptr;
}

QByteArray load(const Source &source, bool allowDownload);
}
