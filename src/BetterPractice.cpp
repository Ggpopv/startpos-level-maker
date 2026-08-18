#include <Geode/Geode.hpp>
#include <Geode/modify/EndLevelLayer.hpp>
#include <Geode/modify/CameraTriggerGameObject.hpp>

#include <Geode/binding/CheckpointObject.hpp>
#include <Geode/binding/CameraTriggerGameObject.hpp>
#include <Geode/binding/LevelEditorLayer.hpp>
#include <Geode/binding/EndLevelLayer.hpp>
#include <Geode/binding/GameLevelManager.hpp>
#include <Geode/binding/GJGameLevel.hpp>
#include <Geode/binding/LevelSettingsObject.hpp>
#include <Geode/binding/PlayLayer.hpp>
#include <Geode/binding/PlayerCheckpoint.hpp>
#include <Geode/binding/PlayerObject.hpp>
#include <Geode/binding/StartPosObject.hpp>
#include <fmt/format.h>
#include <algorithm>
#include <bit>
#include <cmath>
#include <memory>
#include <string>
#include <vector>

using namespace geode::prelude;

namespace better_practice {

// ---------------------------------------------------------------------------
// 2.2 camera-control safety
// ---------------------------------------------------------------------------

// Generated-export marker. True only while an export run is in progress or the
// exported copy is open in the editor. Camera triggers fire their camera state
// exactly when the player crosses them; levels that rely on camera mode objects
// can end up completing early ("beating the level in the middle of the startpos")
// because leftover static-camera state from a practice run resolves the end
// portal prematurely. Skipping camera trigger effects during export neutralises
// that behaviour without touching the copied level data.
static std::atomic<bool> g_exporting = false;

static int gameMode(PlayerCheckpoint const* checkpoint) {
    if (!checkpoint)
        return 0;
    return checkpoint->m_isShip   ? 1
        : checkpoint->m_isBall    ? 2
        : checkpoint->m_isBird    ? 3
        : checkpoint->m_isDart    ? 4
        : checkpoint->m_isRobot   ? 5
        : checkpoint->m_isSpider  ? 6
        : checkpoint->m_isSwing   ? 7
        : 0;
}

static int gameMode(PlayerCheckpoint* checkpoint) {
    if (!checkpoint)
        return 0;
    return checkpoint->m_isShip   ? 1
        : checkpoint->m_isBall    ? 2
        : checkpoint->m_isBird    ? 3
        : checkpoint->m_isDart    ? 4
        : checkpoint->m_isRobot   ? 5
        : checkpoint->m_isSpider  ? 6
        : checkpoint->m_isSwing   ? 7
        : 0;
}

static Speed speedFor(float playerSpeed) {
    // Match Clean Startpos's exact Geometry Dash speed mapping.
    if (playerSpeed == .7f)
        return Speed::Slow;
    if (playerSpeed == .9f)
        return Speed::Normal;
    if (playerSpeed == 1.1f)
        return Speed::Fast;
    if (playerSpeed == 1.3f)
        return Speed::Faster;
    return Speed::Fastest;
}

// ---------------------------------------------------------------------------
// Camera offset encoding (Clean Startpos convention)
// ---------------------------------------------------------------------------

static int cleanStartPosCameraOffset(
    PlayLayer* playLayer,
    PlayerCheckpoint* player
) {
    if (!playLayer || !player)
        return 0;

    // Match Clean Startpos's creator: offset is the vertical distance from the
    // ground-layer center to the player's world position, in 30 px units. The
    // checkpoint's GJGameState::m_cameraOffset is a camera-trigger tween value,
    // not the editor Start Position offset, so using it produced incorrect
    // offsets at gamemode portals.
    float center = 0.f;
    if (playLayer->m_groundLayer && playLayer->m_groundLayer2) {
        center = (
            playLayer->m_groundLayer->getPositionY()
            + playLayer->m_groundLayer2->getPositionY()
        ) * 0.5f;
    }
    // PlayerCheckpoint::m_position is the saved player position. Do not add
    // the final live player's parent position: at 2.2 portals that parent can
    // describe a later camera state and corrupt the checkpoint offset.
    float playerY = player->m_position.y;

    float offset = (center - playerY) / 30.f;
    if (offset > 0.f)
        offset += 0.99f;
    return static_cast<int>(offset);
}

static bool configureStartPos(
    PlayLayer* playLayer,
    StartPosObject* startPos,
    CheckpointObject* checkpoint,
    PlayerCheckpoint* player,
    bool primary
) {
    if (!startPos || !checkpoint || !player || !startPos->m_startSettings)
        return false;

    auto settings = startPos->m_startSettings;
    settings->m_startsWithStartPos = true;
    settings->m_startMode = gameMode(player);
    settings->m_startSpeed = speedFor(player->m_playerSpeed);
    settings->m_startMini = player->m_isMini;
    settings->m_startDual = primary
        && checkpoint->m_player2Checkpoint != nullptr
        && checkpoint->m_gameState.m_isDualMode;
    settings->m_mirrorMode = checkpoint->m_gameState.m_unkBool10;
    settings->m_rotateGameplay = player->m_isSideways;
    settings->m_isFlipped = player->m_isUpsideDown;
    settings->m_reverseGameplay = player->m_isGoingLeft;

    // These are the native Clean Startpos controls. Target channel must come
    // from the checkpoint's active 2.2 channel, not the level's default.
    // Target order is an editor-side priority and has no separate per-player
    // value in PlayerCheckpoint, so preserve the native default of zero.
    settings->m_targetOrder = 0;
    settings->m_targetChannel = checkpoint->m_gameState.m_currentChannel;
    settings->m_resetCamera = false;
    settings->m_disableStartPos = false;

    // Clean Startpos stores the exact float velocity by preserving its IEEE
    // bits in the native integer spawn-group field. This is required for
    // portal checkpoints where the velocity is not an ordinary integer.
    settings->m_spawnGroup = std::bit_cast<int>(static_cast<float>(player->m_yVelocity));

    // The dependency interprets these StartPosObject fields as its custom
    // Free Mode and camera-offset values. Apply them to both linked halves so
    // the generated object contains the complete checkpoint state.
    startPos->m_isIceBlock = checkpoint->m_gameState.m_isFreeMode;
    startPos->m_controlID = primary ? cleanStartPosCameraOffset(playLayer, player) : 0;

    auto position = player->m_position;
    startPos->setStartPos(position);
    startPos->setPosition(position);
    return true;
}

// ---------------------------------------------------------------------------
// Export: one editor instance, saved copy, opened in the same editor layer
// ---------------------------------------------------------------------------

static bool collectCheckpoints(PlayLayer* playLayer, std::vector<CheckpointObject*>& out) {
    if (!playLayer || !playLayer->m_level || !playLayer->m_checkpointArray)
        return false;
    out.clear();
    for (auto checkpoint : CCArrayExt<CheckpointObject*>(playLayer->m_checkpointArray)) {
        if (checkpoint && checkpoint->m_player1Checkpoint)
            out.push_back(checkpoint);
    }
    return !out.empty();
}

static void exportPracticeRun(PlayLayer* playLayer) {
    auto manager = GameLevelManager::sharedState();

    std::vector<CheckpointObject*> checkpoints;
    if (!collectCheckpoints(playLayer, checkpoints)) {
        FLAlertLayer::create(
            "Startpos Level Maker",
            "There are no checkpoints still preserved at the end of this practice run.",
            "OK"
        )->show();
        return;
    }

    auto copy = manager->createNewLevel();
    if (!copy) {
        FLAlertLayer::create("Startpos Level Maker", "The editable level copy could not be created.", "OK")->show();
        return;
    }

    // Copy the metadata and the object string in one pass instead of opening
    // and parsing the level twice.
    copy->copyLevelInfo(playLayer->m_level);
    copy->m_levelString = playLayer->m_level->m_levelString;
    copy->m_levelName = std::string(playLayer->m_level->m_levelName) + " - Startpos";
    copy->m_isEditable = true;
    copy->m_localOrSaved = true;
    copy->m_hasBeenModified = true;

    auto editor = LevelEditorLayer::create(copy, false);
    if (!editor) {
        FLAlertLayer::create(
            "Startpos Level Maker",
            "The copied level could not be loaded into the editor for Start Position creation.",
            "OK"
        )->show();
        return;
    }


    // Allocate link IDs above any existing linked Start Positions in the copy.
    // Clean Startpos aliases m_objectMaterial as m_linkId and rebuilds the
    // primary/secondary map when the editor loads the generated objects.
    int nextLinkId = 1;
    for (auto obj : CCArrayExt<GameObject*>(editor->m_objects)) {
        if (!obj || (obj->m_objectID != 31 && obj->m_objectID != 34))
            continue;
        nextLinkId = std::max(nextLinkId, static_cast<int>(obj->m_objectMaterial) + 1);
    }

    size_t exported = 0;
    for (auto checkpoint : checkpoints) {
        if (!checkpoint || !checkpoint->m_player1Checkpoint)
            continue;

        bool isDual = checkpoint->m_player2Checkpoint != nullptr
            && checkpoint->m_gameState.m_isDualMode;
        short linkId = 0;
        if (isDual)
            linkId = static_cast<short>(std::clamp(nextLinkId++, 1, 32767));

        auto p1Pos = checkpoint->m_player1Checkpoint->m_position;
        // Clean Startpos creates object 31 from this exact serialized form.
        // Include the link field before customSetup runs, so Clean Startpos
        // registers the primary and secondary pair in its Links table.
        auto primaryString = isDual
            ? fmt::format("1,31,2,{},3,{},121,{}", p1Pos.x, p1Pos.y - 90.f, linkId)
            : fmt::format("1,31,2,{},3,{}", p1Pos.x, p1Pos.y - 90.f);
        auto primaryObjects = editor->createObjectsFromString(
            primaryString,
            true,
            true
        );
        if (!primaryObjects || primaryObjects->count() == 0)
            continue;
        auto primary = static_cast<StartPosObject*>(primaryObjects->objectAtIndex(0));
        if (!configureStartPos(playLayer, primary, checkpoint, checkpoint->m_player1Checkpoint, true))
            continue;
        ++exported;

        // A dual checkpoint has two independent player states. A single native
        // Start Position cannot preserve player 2's mode, gravity, mini state,
        // reverse state, or velocity, so create the linked object pair that
        // Clean Startpos expects for complete dual-state restoration.
        if (isDual) {
            auto p2Pos = checkpoint->m_player2Checkpoint->m_position;
            auto secondaryObjects = editor->createObjectsFromString(
                fmt::format("1,34,2,{},3,{},121,{}", p2Pos.x, p2Pos.y - 90.f, linkId),
                true,
                true
            );
            if (!secondaryObjects || secondaryObjects->count() == 0)
                continue;
            auto secondary = static_cast<StartPosObject*>(secondaryObjects->objectAtIndex(0));
            auto player2 = checkpoint->m_player2Checkpoint;
            auto secondaryMode = gameMode(player2);
            // This is Clean Startpos's encodeSettings mapping for object 34:
            // secondary settings are stored in native hidden StartPos flags.
            secondary->m_isNonStickX = (secondaryMode & 0b100) >> 2;
            secondary->m_isNonStickY = (secondaryMode & 0b010) >> 1;
            secondary->m_isDontBoostY = secondaryMode & 0b001;
            secondary->m_isExtraSticky = player2->m_isUpsideDown;
            secondary->m_isScaleStick = player2->m_isMini;
            secondary->m_isDontBoostX = player2->m_isGoingLeft;
            secondary->m_hasExtendedCollision = false;
            // The object is required for dual runtime state but should not be
            // presented as a second editable Start Position in the editor.
            secondary->m_isHide = true;
            secondary->setVisible(false);
            {
                // Clean Startpos reads player 2's velocity from the primary
                // settings object's hidden kA44 field when the linked object
                // is loaded, rather than from the secondary object's spawn
                // group. Preserve the exact IEEE-754 bits there as well.
                primary->m_startSettings->m_propertykA44 = std::bit_cast<int>(
                    static_cast<float>(checkpoint->m_player2Checkpoint->m_yVelocity)
                );

                primary->m_objectMaterial = linkId;
                secondary->m_objectMaterial = linkId;
                ++exported;
            }
        }
    }

    if (exported == 0) {
        FLAlertLayer::create("Startpos Level Maker", "No valid Start Positions could be generated.", "OK")->show();
        return;
    }

    copy->m_levelString = editor->getLevelString();
    copy->setObjectCount(copy->m_objectCount.value() + static_cast<int>(exported));
    copy->levelWasAltered();

    manager->saveLevel(copy);
    manager->m_returnToLocalLevels = true;

    // Reuse the already-populated editor layer; a second editor for the same
    // level caused the previous one-time crash when the generated level was
    // playtested and edited again.
    auto scene = cocos2d::CCScene::create();
    if (!scene) {
        FLAlertLayer::create(
            "Startpos Level Maker",
            "The generated copy was saved, but the editor scene could not be created.",
            "OK"
        )->show();
        return;
    }
    AppDelegate::get()->m_runningScene = scene;
    scene->addChild(editor);
    scene->setObjType(cocos2d::CCObjectType::LevelEditorLayer);
    cocos2d::CCDirector::sharedDirector()->replaceScene(
        cocos2d::CCTransitionFade::create(0.5f, scene)
    );
}

// ---------------------------------------------------------------------------
// Confirmation popup: every export is manual and includes every preserved checkpoint.
class BetterPracticeModePopup
: public FLAlertLayer,
  public FLAlertLayerProtocol {
public:
    static BetterPracticeModePopup* create(PlayLayer* playLayer) {
        auto custom = new BetterPracticeModePopup();
        custom->m_playLayer = playLayer;
        if (!custom->init(
            custom,
            "Startpos Level Maker",
            "Create an editable copy using every preserved practice checkpoint as a Start Position?",
            "Cancel",
            "Create",
            330.f,
            false,
            140.f,
            1.f
        )) {
            custom->release();
            return nullptr;
        }
        custom->autorelease();
        return custom;
    }

    void FLAlert_Clicked(FLAlertLayer*, bool btn2) override {
        if (btn2)
            this->startExport();
    }

private:
    void startExport();

    PlayLayer* m_playLayer = nullptr;
    bool m_started = false;
};

void BetterPracticeModePopup::startExport() {
    if (m_started)
        return;
    m_started = true;
    this->keyBackClicked();
    if (m_playLayer)
        exportPracticeRun(m_playLayer);
}


// ---------------------------------------------------------------------------
// End-level button (right edge of the active screen)
// ---------------------------------------------------------------------------

class $modify(BetterPracticeEndLevelLayer, EndLevelLayer) {
    void customSetup() {
        EndLevelLayer::customSetup();

        if (!Mod::get()->getSettingValue<bool>("button-enabled"))
            return;
        if (!m_playLayer || !m_playLayer->m_isPracticeMode || !m_playLayer->m_checkpointArray)
            return;
        if (getChildByID("better-practice-menu"))
            return;

        auto buttonSprite = ButtonSprite::create(
            "Startpos", 92, true, "goldFont.fnt", "GJ_button_01.png", 0.f, 0.75f
        );
        auto button = CCMenuItemExt::createSpriteExtra(
            buttonSprite, [playLayer = m_playLayer](CCObject*) {
                if (!playLayer || !playLayer->m_checkpointArray || playLayer->m_checkpointArray->count() == 0) {
                    FLAlertLayer::create(
                        "Startpos Level Maker",
                        "There are no checkpoints still preserved at the end of this practice run.",
                        "OK"
                    )->show();
                    return;
                }
                // The confirmation popup is centered by FLAlertLayer and exports
                // every checkpoint still preserved at the end of the run.
                auto popup = BetterPracticeModePopup::create(playLayer);
                if (popup)
                    popup->show();
            }
        );
        button->setID("better-practice-button");

        auto menu = CCMenu::create();
        menu->setID("better-practice-menu");
        menu->addChild(button);
        auto winSize = CCDirector::sharedDirector()->getWinSize();
        auto buttonSize = buttonSprite->getContentSize();
        menu->setContentSize(buttonSize);
        menu->setPosition({
            winSize.width - buttonSize.width * 0.5f - 6.f,
            winSize.height - buttonSize.height * 0.5f - 6.f
        });
        addChild(menu, 1000);
    }
};

// ---------------------------------------------------------------------------
// 2.2 camera-control trigger guard
// ---------------------------------------------------------------------------

class $modify(BetterPracticeCameraTrigger, CameraTriggerGameObject) {
    void triggerObject(GJBaseGameLayer* layer, int uniqueID, gd::vector<int> const* remapKeys) {
        // Neutralise camera triggers while the exported copy exists: they are
        // the common cause of the level completing itself in the middle of a
        // Start Position on camera-control levels.
        if (g_exporting)
            return;
        CameraTriggerGameObject::triggerObject(layer, uniqueID, remapKeys);
    }
};

} // namespace better_practice
