#pragma once

#include <m3/cut_mask.hpp>
#include <m3/ui.hpp>

namespace demo {

using FindCut = std::function<m3::Action(const m3::ImageBitmap&, m3::CutDone)>;

enum class PickKind { Photo, Video, Audio };

struct PickReply {
    m3::ImageBitmap photo;
    std::string uri, title, issue;
};

using PickDone = std::function<void(PickReply)>;
using PickFile = std::function<m3::Action(PickKind, PickDone)>;

struct ClipSrc {
    std::string uri, title;
    PickKind kind = PickKind::Video;
    std::shared_ptr<const std::string> file;
    bool operator==(const ClipSrc& clip) const {
        return uri == clip.uri && title == clip.title && kind == clip.kind;
    }
};

struct ClipView {
    int ms = 0, at = 0, rate = 100;
    bool playing = false, loading = true;
    std::shared_ptr<const std::vector<m3::ImageBitmap>> thumbs;
    std::string issue;
};

using ClipDone = std::function<void(const ClipView&)>;

struct ClipOps {
    std::function<m3::Action(const ClipSrc&, ClipDone)> open;
    std::function<m3::ImageBitmap()> frame;
    std::function<void(bool, int, int)> play;
    std::function<void(int)> seek, rate;
};

struct CamView {
    bool ready = false;
    std::string issue;
    int flash = 0;
    float max_zoom = 1;
    bool running = false, denied = false;
};

struct CamShot {
    m3::ImageBitmap image;
    std::optional<ClipSrc> video;
};

using ShotDone = std::function<void(CamShot, const std::string&)>;

struct CamOps {
    std::function<m3::Action(bool, std::function<void(const CamView&)>)> open;
    std::function<m3::ImageBitmap()> frame;
    // An accepted shot completes on the UI thread, with an empty result on cancellation.
    std::function<bool(ShotDone)> snap, record;
    std::function<void(bool)> end;
    std::function<void(int)> lamp;
    std::function<void(float)> zoom;
    std::function<void(float, float)> focus;
};

struct MediaOps {
    FindCut subjects;
    PickFile pick;
    ClipOps clip;
    CamOps camera;
};

} // namespace demo
