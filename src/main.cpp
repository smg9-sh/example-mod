#include <Geode/Geode.hpp>
#include <Geode/modify/RewardUnlockLayer.hpp>
#include <Geode/modify/MenuLayer.hpp>
#include <random>
#include <vector>
#include <filesystem>

#define PL_MPEG_IMPLEMENTATION
#include <pl_mpeg.h>

using namespace geode::prelude;

// --- tweak these if the look is off ---
// brightness (0-255) at or below KEY_LOW = fully transparent (the black background)
// brightness at or above KEY_HIGH = fully opaque; in between = soft edge
static const int KEY_LOW = 20;
static const int KEY_HIGH = 60;
// how dark the game behind the clip gets (0 = not at all, 255 = black)
static const int DIM_AMOUNT = 110;
// --------------------------------------

struct Item {
    const char* file;   // clip name: <file>.mpg + <file>.ogg
    const char* name;   // shown on the test button
    int weight;         // drop weight (higher = more common)
};

static const Item ITEMS[] = {
    {"gizmo",     "Sprite Gizmo",   30},
    {"jamtrack",  "Jam Track",      25},
    {"backbling", "Backbling",      25},
    {"loading",   "Loading Screen", 15},
    {"pirate",    "Pirate Token",    5},
};
static const int ITEM_COUNT = sizeof(ITEMS) / sizeof(ITEMS[0]);

class VideoPopup : public CCLayerColor {
    plm_t* m_plm = nullptr;
    CCSprite* m_sprite = nullptr;
    std::vector<uint8_t> m_rgba;
    int m_w = 0, m_h = 0;       // video size in pixels
    float m_pw = 0, m_ph = 0;   // video size in points (pixels / content scale)
    bool m_closing = false;

public:
    static VideoPopup* create(std::string const& file) {
        auto ret = new VideoPopup();
        if (ret->init(file)) {
            ret->autorelease();
            return ret;
        }
        delete ret;
        return nullptr;
    }

    ~VideoPopup() {
        if (m_plm) plm_destroy(m_plm);
    }

    bool init(std::string const& file) {
        if (!CCLayerColor::initWithColor({0, 0, 0, static_cast<GLubyte>(DIM_AMOUNT)})) return false;

        auto dir = Mod::get()->getResourcesDir();
        auto videoPath = dir / (file + ".mpg");
        auto audioPath = dir / (file + ".ogg");

        m_plm = plm_create_with_filename(videoPath.string().c_str());
        if (!m_plm) return false;
        plm_set_audio_enabled(m_plm, false);
        plm_set_loop(m_plm, false);
        m_w = plm_get_width(m_plm);
        m_h = plm_get_height(m_plm);
        m_rgba.resize(static_cast<size_t>(m_w) * m_h * 4);
        plm_set_video_decode_callback(m_plm, &VideoPopup::onVideoFrame, this);

        // convert pixel size to points so the display area matches the texture
        float factor = CCDirector::get()->getContentScaleFactor();
        if (factor < 1.f) factor = 1.f;
        m_pw = m_w / factor;
        m_ph = m_h / factor;

        auto winSize = CCDirector::get()->getWinSize();

        m_sprite = CCSprite::create();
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

        if (std::filesystem::exists(std::filesystem::path(audioPath.string()))) {
            FMODAudioEngine::sharedEngine()->playEffect(audioPath.string(), 1.f, 1.f, 1.f);
        }

        this->scheduleUpdate();
        return true;
    }

    static void onVideoFrame(plm_t*, plm_frame_t* frame, void* user) {
        static_cast<VideoPopup*>(user)->uploadFrame(frame);
    }

    void uploadFrame(plm_frame_t* frame) {
        plm_frame_to_rgba(frame, m_rgba.data(), m_w * 4);

        // luma key: black -> transparent, everything else -> opaque
        size_t pixels = static_cast<size_t>(m_w) * m_h;
        for (size_t i = 0; i < pixels; i++) {
            uint8_t* p = &m_rgba[i * 4];
            int m = std::max(p[0], std::max(p[1], p[2]));
            int a;
            if (m <= KEY_LOW) a = 0;
            else if (m >= KEY_HIGH) a = 255;
            else a = (m - KEY_LOW) * 255 / (KEY_HIGH - KEY_LOW);
            p[3] = static_cast<uint8_t>(a);
        }

        auto tex = new CCTexture2D();
        if (tex->initWithData(
                m_rgba.data(), kCCTexture2DPixelFormat_RGBA8888,
                m_w, m_h, CCSize(m_pw, m_ph))) {
            m_sprite->setTexture(tex);
            // rect is in points; cocos converts it to pixels using the content scale
            m_sprite->setTextureRect(CCRect(0, 0, m_pw, m_ph));
            // normal alpha blend; set after setTexture because it resets the blend mode
            ccBlendFunc blend = {GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA};
            m_sprite->setBlendFunc(blend);
        }
        tex->release();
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
        this->unscheduleUpdate();
        this->removeFromParentAndCleanup(true);
    }
};

static void playItem(Item const& item) {
    auto path = Mod::get()->getResourcesDir() / (std::string(item.file) + ".mpg");
    if (!std::filesystem::exists(std::filesystem::path(path.string()))) {
        FLAlertLayer::create(
            "Missing video",
            fmt::format("Couldn't find:\n{}", path.string()),
            "OK"
        )->show();
        return;
    }
    auto popup = VideoPopup::create(item.file);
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
    bool init(int chestID, RewardsPage* page) {
        if (!RewardUnlockLayer::init(chestID, page)) return false;
        // DEBUG: remove once we know the chest hook works
        Notification::create("DEBUG: chest screen opened (init)", NotificationIcon::Info, 3.f)->show();
        return true;
    }

    void showCollectReward(GJRewardItem* item) {
        RewardUnlockLayer::showCollectReward(item);
        // DEBUG: remove once we know the chest hook works
        Notification::create("DEBUG: reward collected (showCollectReward)", NotificationIcon::Success, 3.f)->show();

        static std::mt19937 rng(std::random_device{}());
        std::uniform_real_distribution<double> dist(0.0, 100.0);
        double chance = Mod::get()->getSettingValue<double>("chance");
        if (dist(rng) < chance) {
            playItem(pickItem());
        }
    }
};

class $modify(TestMenu, MenuLayer) {
    bool init() {
        if (!MenuLayer::init()) return false;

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
