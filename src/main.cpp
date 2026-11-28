#include <Geode/Geode.hpp>
#include <Geode/modify/RewardUnlockLayer.hpp>
#include <Geode/modify/MenuLayer.hpp>
#include <random>

using namespace geode::prelude;

class $modify(TreasureRewardLayer, RewardUnlockLayer) {
    bool init(int chestID, RewardsPage* page) {
        if (!RewardUnlockLayer::init(chestID, page)) return false;
        Notification::create("DEBUG: chest screen opened (init)", NotificationIcon::Info, 3.f)->show();
        return true;
    }

    void showCollectReward(GJRewardItem* item) {
        RewardUnlockLayer::showCollectReward(item);
        Notification::create("DEBUG: reward collected (showCollectReward)", NotificationIcon::Success, 3.f)->show();

        static std::mt19937 rng(std::random_device{}());
        std::uniform_real_distribution<double> dist(0.0, 100.0);

        double chance = Mod::get()->getSettingValue<double>("chance");
        if (dist(rng) < chance) {
            FLAlertLayer::create(
                "Treasure Hunters",
                "You found the <cy>Pirate Token</c>!",
                "OK"
            )->show();
        }
    }
};

class $modify(TestMenu, MenuLayer) {
    bool init() {
        if (!MenuLayer::init()) return false;

        auto btn = CCMenuItemSpriteExtra::create(
            ButtonSprite::create("Test"),
            this,
            menu_selector(TestMenu::onTest)
        );
        auto menu = CCMenu::create();
        menu->addChild(btn);
        auto winSize = CCDirector::get()->getWinSize();
        menu->setPosition({winSize.width - 45.f, winSize.height - 30.f});
        this->addChild(menu);
        return true;
    }

    void onTest(CCObject*) {
        FLAlertLayer::create(
            "Treasure Hunters",
            "You found the <cy>Pirate Token</c>!",
            "OK"
        )->show();
    }
};
