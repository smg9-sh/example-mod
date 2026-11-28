#include <Geode/Geode.hpp>
#include <Geode/modify/RewardUnlockLayer.hpp>
#include <Geode/modify/MenuLayer.hpp>
#include <random>
#include <vector>
#include <algorithm>
#include <functional>
#include <filesystem>

#define PL_MPEG_IMPLEMENTATION
#include <pl_mpeg.h>

using namespace geode::prelude;

struct Item {
    const char* file;
    const char* name;
    int weight;
    bool keyed;
};

static const Item ITEMS[] = {
    {"gizmo",     "Sprite Gizmo",   30, true},
    {"jamtrack",  "Jam Track",      25, false},
    {"backbling", "Backbling",      25, false},
    {"loading",   "Loading Screen", 15, false},
    {"pirate",    "Pirate Token",    5, true},
};
static const int ITEM_COUNT = sizeof(ITEMS) / sizeof(ITEMS[0]);

static bool g_videoActive = false;

static void debugToast(std::string const& msg, NotificationIcon icon = NotificationIcon::Info) {
    if (!Mod::get()->getSettingValue<bool>("debug-toasts")) return;
    Notification::create(msg, icon, 3.f)->show();
}

class DelayedCall : public CCNode {
    std::function<void()> m_fn;

public:
    static void run(float delay, std::function<void()> fn) {
        auto scene = CCDirector::get()->getRunningScene();
        if (!scene) return;
        auto node = new DelayedCall();
        if (node->init()) {
            node->autorelease();
            node->m_fn = std::move(fn);
            scene->addChild(node);
            node->scheduleOnce(schedule_selector(DelayedCall::fire), delay);
        } else {
            delete node;
        }
    }

    void fire(float) {
        auto fn = std::move(m_fn);
        m_fn = nullptr;
        this->retain();
        this->removeFromParentAndCleanup(true);
        if (fn) fn();
        this->release();
    }
};

class VideoPopup : public CCLayerColor {
    plm_t* m_plm = nullptr;
    CCSprite* m_sprite = nullptr;
    CCTexture2D* m_tex = nullptr;
    std::vector<uint8_t> m_rgba;
    std::vector<uint8_t> m_mask;
    int m_w = 0, m_h = 0;
    float m_pw = 0, m_ph = 0;
    bool m_keyed = true;
    bool m_closing = false;
    bool m_registered = false;
    bool m_musicMuted = false;
    float m_savedMusicVolume = 1.f;

public:
    static VideoPopup* create(std::string const& file, bool keyed) {
        auto ret = new VideoPopup();
        if (ret->init(file, keyed)) {
            ret->autorelease();
            return ret;
        }
        delete ret;
        return nullptr;
    }

    ~VideoPopup() {
        if (m_plm) plm_destroy(m_plm);
        if (m_tex) m_tex->release();
        this->restoreMusic();
        if (m_registered) g_videoActive = false;
    }

    void muteMusic() {
        if (m_musicMuted) return;
        auto fmod = FMODAudioEngine::sharedEngine();
        m_savedMusicVolume = fmod->getBackgroundMusicVolume();
        fmod->setBackgroundMusicVolume(0.f);
        fmod->pauseAllMusic(true);
        m_musicMuted = true;
    }

    void restoreMusic() {
        if (!m_musicMuted) return;
        m_musicMuted = false;
        auto fmod = FMODAudioEngine::sharedEngine();
        fmod->resumeAllMusic();
        fmod->setBackgroundMusicVolume(m_savedMusicVolume);
    }

    bool init(std::string const& file, bool keyed) {
        if (!CCLayerColor::initWithColor({0, 0, 0, 110})) return false;
        m_keyed = keyed;

        auto dir = Mod::get()->getResourcesDir();
        auto videoPath = dir / (file + ".mpg");
        auto audioPath = dir / (file + ".ogg");

        m_plm = plm_create_with_filename(videoPath.string().c_str());
        if (!m_plm) return false;
        plm_set_audio_enabled(m_plm, false);
        plm_set_loop(m_plm, false);
        m_w = plm_get_width(m_plm);
        m_h = plm_get_height(m_plm);
        m_rgba.assign(static_cast<size_t>(m_w) * m_h * 4, 0);
        plm_set_video_decode_callback(m_plm, &VideoPopup::onVideoFrame, this);

        if (!m_keyed) {
            m_mask.resize(static_cast<size_t>(m_w) * m_h);
            float fx = std::max(1.f, m_w * 0.12f);
            float fy = std::max(1.f, m_h * 0.12f);
            for (int y = 0; y < m_h; y++) {
                float ty = std::min(1.f, std::min(y, m_h - 1 - y) / fy);
                for (int x = 0; x < m_w; x++) {
                    float tx = std::min(1.f, std::min(x, m_w - 1 - x) / fx);
                    float t = std::min(tx, ty);
                    float s = t * t * (3.f - 2.f * t);
                    m_mask[static_cast<size_t>(y) * m_w + x] = static_cast<uint8_t>(s * 255.f);
                }
            }
        }

        float factor = CCDirector::get()->getContentScaleFactor();
        if (factor < 1.f) factor = 1.f;
        m_pw = m_w / factor;
        m_ph = m_h / factor;

        m_tex = new CCTexture2D();
        if (!m_tex->initWithData(
                m_rgba.data(), kCCTexture2DPixelFormat_RGBA8888,
                m_w, m_h, CCSize(m_pw, m_ph))) {
            return false;
        }

        auto winSize = CCDirector::get()->getWinSize();

        m_sprite = CCSprite::create();
        m_sprite->setTexture(m_tex);
        m_sprite->setTextureRect(CCRect(0, 0, m_pw, m_ph));
        ccBlendFunc blend = {GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA};
        m_sprite->setBlendFunc(blend);
        m_sprite->setPosition({winSize.width / 2, winSize.height / 2});
        float scale = std::min(winSize.width * 0.9f / m_pw, winSize.height * 0.9f / m_ph);
        m_sprite->setScale(scale);
        this->addChild(m_sprite);

        auto skip = CCMenuItemSpriteExtra::create(
            ButtonSprite::create("Skip"), this, menu_selector(VideoPopup::onSkip)
        );
        skip->setScale(0.5f);
        auto menu = CCMenu::create();
        menu->setPosition({0, 0});
        skip->setPosition({winSize.width - 40.f, 20.f});
        menu->addChild(skip);
        this->addChild(menu);

        this->muteMusic();

        if (std::filesystem::exists(std::filesystem::path(audioPath.string()))) {
            FMODAudioEngine::sharedEngine()->playEffect(audioPath.string(), 1.f, 1.f, 1.f);
        }

        g_videoActive = true;
        m_registered = true;

        this->scheduleUpdate();
        return true;
    }

    static void onVideoFrame(plm_t*, plm_frame_t* frame, void* user) {
        static_cast<VideoPopup*>(user)->uploadFrame(frame);
    }

    void uploadFrame(plm_frame_t* frame) {
        if (!m_tex) return;
        plm_frame_to_rgba(frame, m_rgba.data(), m_w * 4);

        size_t pixels = static_cast<size_t>(m_w) * m_h;
        if (m_keyed) {
            for (size_t i = 0; i < pixels; i++) {
                uint8_t* p = &m_rgba[i * 4];
                int m = std::max(p[0], std::max(p[1], p[2]));
                int a;
                if (m <= 20) a = 0;
                else if (m >= 60) a = 255;
                else a = (m - 20) * 255 / 40;
                p[3] = static_cast<uint8_t>(a);
            }
        } else {
            for (size_t i = 0; i < pixels; i++) {
                m_rgba[i * 4 + 3] = m_mask[i];
            }
        }

        glBindTexture(GL_TEXTURE_2D, m_tex->getName());
        glTexSubImage2D(GL_TEXTURE_2D, 0, 0, 0, m_w, m_h, GL_RGBA, GL_UNSIGNED_BYTE, m_rgba.data());
    }

    void update(float dt) override {
        if (m_closing || !m_plm) return;
        plm_decode(m_plm, std::min(dt, 0.1f));
        if (plm_has_ended(m_plm)) this->close();
    }

    void onSkip(CCObject*) { this->close(); }

    void close() {
        if (m_closing) return;
        m_closing = true;
        this->restoreMusic();
        this->unscheduleUpdate();
        this->removeFromParentAndCleanup(true);
    }
};

static bool hasClip(Item const& item) {
    auto path = Mod::get()->getResourcesDir() / (std::string(item.file) + ".mpg");
    return std::filesystem::exists(std::filesystem::path(path.string()));
}

static void showTextFallback(Item const& item) {
    auto soundPath = Mod::get()->getResourcesDir() / std::string("gizmo.ogg");
    if (std::filesystem::exists(std::filesystem::path(soundPath.string()))) {
        FMODAudioEngine::sharedEngine()->playEffect(soundPath.string(), 1.f, 1.f, 1.f);
    }
    FLAlertLayer::create(
        "YOU FOUND:",
        fmt::format(
            "<cy>{}</c>\n\n(there isn't a clip for this reward yet, sorry! D:)",
            item.name
        ),
        "OK"
    )->show();
}

static void startItem(Item const& item) {
    if (g_videoActive) return;

    if (!hasClip(item)) {
        showTextFallback(item);
        return;
    }
    auto popup = VideoPopup::create(item.file, item.keyed);
    if (!popup) {
        FLAlertLayer::create(
            "Video error",
            fmt::format("Couldn't open {}.mpg (wrong format?)", item.file),
            "OK"
        )->show();
        return;
    }
    CCDirector::get()->getRunningScene()->addChild(popup, 9999);
}

static void playItem(Item const& item) {
    if (g_videoActive) return;
    Item const* ptr = &item;
    DelayedCall::run(2.f, [ptr]() {
        startItem(*ptr);
    });
}

static Item const& pickItem() {
    static std::mt19937 rng(std::random_device{}());
    int total = 0;
    for (auto const& i : ITEMS) total += i.weight;
    int roll = std::uniform_int_distribution<int>(0, total - 1)(rng);
    for (auto const& i : ITEMS) {
        if (roll < i.weight) return i;
        roll -= i.weight;
    }
    return ITEMS[0];
}

class $modify(TreasureRewardLayer, RewardUnlockLayer) {
    struct Fields {
        bool rolled = false;
    };

    void tryRoll(char const* from) {
        debugToast(fmt::format("DEBUG: {} called", from));

        if (m_fields->rolled) return;
        m_fields->rolled = true;

        static std::mt19937 rng(std::random_device{}());
        std::uniform_real_distribution<double> dist(0.0, 100.0);
        double chance = Mod::get()->getSettingValue<double>("chance");
        double roll = dist(rng);
        bool hit = roll < chance;

        debugToast(
            fmt::format("DEBUG: rolled {:.1f} vs chance {:.1f} -> {}", roll, chance, hit ? "HIT" : "miss"),
            hit ? NotificationIcon::Success : NotificationIcon::Warning
        );

        if (hit) playItem(pickItem());
    }

    bool init(int chestID, RewardsPage* page) {
        if (!RewardUnlockLayer::init(chestID, page)) return false;
        debugToast("DEBUG: chest screen opened (init)");
        return true;
    }

    bool showCollectReward(GJRewardItem* item) {
        bool result = RewardUnlockLayer::showCollectReward(item);
        this->tryRoll("showCollectReward");
        return result;
    }

    void playRewardEffect() {
        RewardUnlockLayer::playRewardEffect();
        this->tryRoll("playRewardEffect");
    }

    void step2() {
        RewardUnlockLayer::step2();
        this->tryRoll("step2");
    }

    void step3() {
        RewardUnlockLayer::step3();
        this->tryRoll("step3");
    }

    void showCloseButton() {
        RewardUnlockLayer::showCloseButton();
        this->tryRoll("showCloseButton");
    }
};

class $modify(TestMenu, MenuLayer) {
    bool init() {
        if (!MenuLayer::init()) return false;

        if (!Mod::get()->getSettingValue<bool>("show-test-buttons")) return true;

        auto menu = CCMenu::create();
        menu->setPosition({0, 0});
        auto winSize = CCDirector::get()->getWinSize();

        for (int i = 0; i < ITEM_COUNT; i++) {
            auto btn = CCMenuItemSpriteExtra::create(
                ButtonSprite::create(ITEMS[i].name), this, menu_selector(TestMenu::onTest)
            );
            btn->setTag(i);
            btn->setScale(0.5f);
            btn->setPosition({winSize.width - 60.f, winSize.height - 30.f - i * 28.f});
            menu->addChild(btn);
        }
        this->addChild(menu);
        return true;
    }

    void onTest(CCObject* sender) {
        int i = static_cast<CCNode*>(sender)->getTag();
        playItem(ITEMS[i]);
    }
};
