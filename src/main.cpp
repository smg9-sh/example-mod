#include <Geode/Geode.hpp>
#include <Geode/modify/RewardUnlockLayer.hpp>
#include <random>

using namespace geode::prelude;

class $modify(TreasureRewardLayer, RewardUnlockLayer) {
    void showCollectReward(GJRewardItem* item) {
        RewardUnlockLayer::showCollectReward(item);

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
