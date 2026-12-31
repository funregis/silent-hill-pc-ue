-- Silent Hill PC - base game script.
-- The engine runs gamedata/scripts/game.lua at boot; a mod replaces this file whole
-- (the highest-priority mod wins). Everything here is optional: a hook that is not
-- defined is simply never called, and without this file nothing changes at all.
--
-- Sandbox: the base/table/string/math libraries only; load, dofile, require, os, io
-- and friends are removed; every call has an instruction budget. API version 2.
--
-- Hooks (all optional):
--   on_boot()              once, right after the script runs
--   on_new_game()          when a new game starts (after the savegame is wiped)
--   on_map_load(map)       every map load; map is the map name, e.g. "map1_s02"
--   on_update()            every frame while the game runs - keep it light
--
-- Per-map scripts: gamedata/maps/<map>/events.lua (or a mod's copy) loads when that map
-- loads and may define on_boot() and on_update() of its own, in a separate sandbox.
--
-- API:
--   sh.log(msg)            log a line (level 0); sh.log(1, msg) for a warning
--   sh.api_version()       this file documents version 2
--   sh.engine.version      the engine version, e.g. "1.0.0" (also .major, .minor, .patch, .at_least(1, 2))
--   sh.flag_get(id)        story/event/pickup flag of the savegame (returns boolean)
--   sh.flag_set(id, v)     set or clear a flag (this is how the plot remembers)
--   sh.give_item(name, n)  put n of an item ("HealthDrink", "mymod:Crowbar"; items/<Name>.json) in the inventory
--   sh.player_pos()        x, y, z of the player, world units (4096 = 1 m)
--   sh.map_name()          the active map's name, e.g. "map1_s02"

-- The base game ships no scripted behaviour of its own but the story's gates of a
-- multiplayer game (below); this file is also a starting point for mods. A minimal mod:
--
--     local seen = {}
--     function on_map_load(map)
--         if not seen[map] then
--             seen[map] = true
--             sh.log("entered " .. map)
--         end
--     end

-- Multiplayer (docs/coop/rules.md): players go through doors and change maps on their own
-- and spread out; the moments the story needs every player together wait here until every
-- living player stands near (sh.coop.gather shows the others are awaited): a boss's start, a
-- way into a room or a map the story does not let anyone leave or stay out of. The keys are a
-- map and the name of its event's handler, or, for an event without a handler (a message, a
-- room's door), the flag the event sets; the values the radius in metres. Alone, or in a game
-- without a session, the hook never runs.
local STORY_GATES = {
    map1_s02 = {MapEvent_LiftPlatform = 10},          -- the lift up to Split Head, one way
    map1_s05 = {Cutscene_CorridorLightFlash = 10},    -- Split Head's fight (the school's boss)
    map4_s03 = {Cutscene_TwinfeelerAttack = 10},      -- the Twinfeeler's fight
    map4_s05 = {M4S05_StairwellEntered = 10},         -- into the stairwell: Cybil, then the Floatstinger
    map5_s00 = {Cutscene_DrainKeyAmbush = 10},        -- the key in the drain: three Hanged Scratchers attack
    map6_s00 = {M6S00_ManholeCoverRemovedSeen = 10},  -- the open manhole: down to the amusement park
    map6_s03 = {Cutscene_HatchClimbUp = 10},          -- up the ladder into the amusement park
    map6_s04 = {Cutscene_CybilBossIntro = 10},        -- Cybil possessed
    map7_s03 = {Cutscene_FinalBossIntro = 10},        -- the last fight
}

-- The story's scenes whose handlers are scripts rather than cutscenes by their shape: every
-- player on the map plays them, as a cutscene, so that a scene that moves the player puts
-- every one of them on the same place (docs/coop/rules.md, section 3).
local STORY_SCENES = {
    map0_s00 = {CutsceneCherylIntoFog = true},            -- Cheryl runs off into the fog
    map0_s01 = {MapEvent_AirScreamerDeath = true},        -- the cafe: the Air Screamer falls
    map1_s02 = {CutsceneCourtyardIntro = true,            -- the other school's courtyard
                CutscenePhoneCall = true,                 -- the telephone in the other school
                MapEvent_LiftPlatform = true},            -- the lift up to Split Head: every player rides it
    map1_s05 = {Cutscene_CorridorLightFlash = true,       -- Split Head appears
                Cutscene_SplitHeadDefeated = true},       -- and falls
    map1_s06 = {Cutscene_OldTownBasement = true},         -- awake after the boss
    map2_s00 = {MapEvent_CherylsSketchbook = true,        -- Cheryl's sketchbook: to school
                MapEvent_AtWaterWorks = true},            -- at the water works
    map3_s05 = {Cutscene_AlessaConfrontation = true},     -- Alessa in the other hospital
    map4_s03 = {Cutscene_TvWallAwakens = true,            -- the wall of televisions
                Cutscene_TwinfeelerTvMessage = true,      -- the message on the screens
                Cutscene_TwinfeelerAttack = true,         -- the Twinfeeler bursts out
                Cutscene_TwinfeelerDive = true},          -- and falls
    map4_s05 = {MapEvent_CybilStairsScene = true,         -- Cybil at the stairs
                MapEvent_CybilAimScene = true},           -- Cybil aims at Harry, back to town
    map6_s01 = {Cutscene_LighthouseCybilLeaves = true},   -- Cybil has not come back
    map6_s02 = {Cutscene_LighthouseAlessa = true},        -- Alessa vanishes in the lighthouse
    map6_s04 = {Cutscene_CybilBossAims = true,            -- Cybil raises her gun
                Cutscene_CybilBossPhaseChange = true},    -- and drops into the water
    map7_s01 = {Cutscene_SlidingDoorsOpen = true},        -- the hospital's doors open by themselves
    map7_s02 = {Cutscene_GhostAlessaCorridor = true},     -- Alessa's ghost in the corridor
    map7_s03 = {Cutscene_EndingGood = true},              -- the good ending
}

-- Two players on one screen (docs/coop/split-screen.md) stay together: every scene and every
-- way to another map waits until both stand within this many metres, then takes both along.
local SPLIT_SCREEN_TOGETHER = 10

-- The name an event goes by in the tables: its handler, else the flag it sets (the base
-- game's without its namespace).
local function story_key(ev)
    if ev.handler ~= "" then return ev.handler end
    return (ev.flag:gsub("^silenthill:", ""))
end

sh.hooks.on("coop.event", function(ev)
    local key = story_key(ev)
    if sh.coop.split_screen() == "on" then
        local scenes = STORY_SCENES[ev.map]
        local plays_for_both = ev.play == "gather" or (scenes ~= nil and scenes[key] == true)
        if ev.kind == "door" then
            ev:set("play", "door")
            plays_for_both = true
        end
        if plays_for_both and not sh.coop.gather(SPLIT_SCREEN_TOGETHER) then
            ev:cancel()
            return
        end
    end
    if key == "" then return end
    local scenes = STORY_SCENES[ev.map]
    if scenes and scenes[key] then
        ev:set("play", "gather")
    end
    local gates = STORY_GATES[ev.map]
    local radius = gates and gates[key]
    if radius and not sh.coop.gather(radius) then
        ev:cancel()
    end
end, {id = "story_gates"})
