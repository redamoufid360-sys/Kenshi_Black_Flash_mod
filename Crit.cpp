#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#include <vector>

#include <boost/unordered_map.hpp>
#include <boost/unordered_set.hpp>
#include <KenshiLib/Include/Debug.h>
#include <cstdlib>
#include <ctime>
#include <cstdio>
#include <string>
#include <kenshi/Damages.h>
#include <KenshiLib/Include/kenshi/Charstats.h>
#include <KenshiLib/Include/kenshi/Character.h>
#include <KenshiLib/Include/kenshi/CharacterHuman.h>
#include <KenshiLib/Include/kenshi/Dialogue.h>
#include <core/Functions.h>
#include <Kenshi/Combat/CombatTechniqueData.h>
#include <KenshiLib/Include/kenshi/GameWorld.h>
#include <KenshiLib/Include/kenshi/combat/CombatClass.h>   // ParticlePool
#include <kenshi/Globals.h>
#include <KenshiLib/Include/kenshi/Enums.h>

// --- Settings ---
const float BASE_CRIT_CHANCE = 0.05f;   // 5% base (set to 1.0f to test)
const float SKILL_CRIT_BONUS = 0.05f;   // up to +5% at max skill
const float CRIT_MULTIPLIER = 2.5f;    // 2.5x damage
const bool ENABLE_SOUND = true;
const bool ENABLE_BUBBLES = true;
const bool ENABLE_SPARKS = true;
const float CRIT_STUN_BONUS = 1.0f;    // extra stagger on crit

float randomFloat()
{
    return (float)rand() / (float)RAND_MAX;
}

// --- Speech bubble ---
void showCritBubble(Character* attacker, Character* victim)
{
    if (attacker == NULL || attacker->dialogue == NULL)
        return;

    attacker->dialogue->sendEvent(victim, EV_INTRODUCING_NEW_SLAVE);
}

// --- Crit sparks (spawned on the main thread) ---
ParticlePool* critPool = NULL;
GameData* critEffect = NULL;
const float SPARK_HEIGHT = 10.0f;          // raise from the feet towards the chest

CRITICAL_SECTION sparkLock;                // keeps the queue safe between threads
std::vector<Ogre::Vector3> pendingSparks;  // positions waiting to be spawned

// Called from the hit hook (any thread): just note where sparks are needed
void queueCritSparks(Character* victim, Character* attacker)
{
    if (victim == NULL || attacker == NULL)
        return;

    Ogre::Vector3 pos = (victim->getPosition() + attacker->getPosition()) * 0.5f;
    pos.y += SPARK_HEIGHT;

    EnterCriticalSection(&sparkLock);
    if (pendingSparks.size() < 20)          // safety cap
        pendingSparks.push_back(pos);
    LeaveCriticalSection(&sparkLock);
}

// Called every frame on the main thread: spawn anything queued
void processCritSparks()
{
    std::vector<Ogre::Vector3> todo;
    EnterCriticalSection(&sparkLock);
    todo.swap(pendingSparks);               // grab the queue and empty it
    LeaveCriticalSection(&sparkLock);
    for (size_t i = 0; i < todo.size(); i++)
    {
        // random spin around the vertical axis, plus a slight random tilt
        Ogre::Quaternion yaw(Ogre::Radian(randomFloat() * 6.2831853f), Ogre::Vector3::UNIT_Y);
        Ogre::Quaternion tilt(Ogre::Radian((randomFloat() - 0.5f) * 0.8f), Ogre::Vector3::UNIT_X);
        Ogre::Quaternion rot = yaw * tilt;

        if (!critPool->addParticle(critEffect, todo[i], rot, NULL))
            ::DebugLog("Crit mod: addParticle returned false (pool full?)");
    }

    if (ou == NULL)
        return;

    if (critPool == NULL)
    {
        critPool = new ParticlePool(10, 1.0f);   // up to 10 effects, 1 second lifetime
        critPool->init();
    }
    critPool->update();                     // now runs every frame, as intended

    if (todo.empty())
        return;

    if (critEffect == NULL)
        critEffect = ou->gamedata.getData("17-Black_Flash.mod");   // crit sparks effect
    if (critEffect == NULL)
    {
        ::DebugLog("Crit mod: spark effect not found");
        return;
    }

    for (size_t i = 0; i < todo.size(); i++)
    {
        if (!critPool->addParticle(critEffect, todo[i], Ogre::Quaternion::IDENTITY, NULL))
            ::DebugLog("Crit mod: addParticle returned false (pool full?)");
    }
}

// --- Main loop hook (main thread, every frame) ---
void (*mainLoop_orig)(GameWorld* self, float time);

void mainLoop_hook(GameWorld* self, float time)
{
    processCritSparks();          // spawn queued sparks on the main thread
    mainLoop_orig(self, time);    // then let the game do its frame
}

// --- Melee hit hook ---
HitMaterialType(*hitByMeleeAttack_orig)(CharacterHuman* self, CutDirection dir, Damages& damage,
    Character* who, CombatTechniqueData* attack, int comboID);

HitMaterialType hitByMeleeAttack_hook(CharacterHuman* self, CutDirection dir, Damages& damage,
    Character* who, CombatTechniqueData* attack, int comboID)
{
    CharStats* stats = (who != NULL) ? who->getStats() : NULL;
    bool unarmed = (stats != NULL && stats->isUnarmed());
    bool isCrit = false;

    // 1. Decide the crit and boost damage BEFORE the game applies it
    if (unarmed)
    {
        float critChance = BASE_CRIT_CHANCE;
        char skillMsg[96];
        ::DebugLog(skillMsg);

        if (randomFloat() < critChance)
        {
            isCrit = true;
            damage.cut *= CRIT_MULTIPLIER;
            damage.blunt *= CRIT_MULTIPLIER;
            damage.pierce *= CRIT_MULTIPLIER;
            damage.extraStun += CRIT_STUN_BONUS;
        }
    }

    // 2. Let the game resolve the hit (block, dodge, damage...)
    HitMaterialType result = hitByMeleeAttack_orig(self, dir, damage, who, attack, comboID);

    // 3. Only celebrate crits that actually landed
    if (isCrit)
    {
        if ((int)result != 0)   // 0 = the attack hit nothing (missed)
        {
            if (ENABLE_SOUND && !self->audioEvent("MartialCrit_Hit", SOUNDRANGE_LONG))
                ::DebugLog("Crit mod: crit sound failed to play");
            if (ENABLE_BUBBLES)
                showCritBubble(who, self);
            if (ENABLE_SPARKS)
                queueCritSparks(self, who);
        }
    }

    return result;
}
// --- Install the effect files into Kenshi's data folders ---
static std::string dirOf(const std::string& path)
{
    size_t p = path.find_last_of("\\/");
    return (p == std::string::npos) ? std::string() : path.substr(0, p + 1);
}
static bool dirExists(const std::string& p)
{
    DWORD a = GetFileAttributesA(p.c_str());
    return a != INVALID_FILE_ATTRIBUTES && (a & FILE_ATTRIBUTE_DIRECTORY);
}

static std::string parentDir(const std::string& dirWithSlash)   // "C:\a\b\" -> "C:\a\"
{
    std::string s = dirWithSlash;
    if (!s.empty())
        s.erase(s.size() - 1);                // drop the trailing slash
    return dirOf(s);
}

static long long fileSize(const std::string& path)
{
    WIN32_FILE_ATTRIBUTE_DATA info;
    if (!GetFileAttributesExA(path.c_str(), GetFileExInfoStandard, &info))
        return -1;
    return ((long long)info.nFileSizeHigh << 32) | info.nFileSizeLow;
}

static void installOne(const std::string& modDir, const std::string& kenshiDir,
    const char* srcName, const char* destPath)
{
    std::string src = modDir + srcName;
    std::string dest = kenshiDir + destPath;

    long long srcSize = fileSize(src);
    if (srcSize < 0)
    {
        char m[700];
        _snprintf(m, sizeof(m), "Crit mod: effect file not found: %s", src.c_str());
        m[sizeof(m) - 1] = 0;
        ::DebugLog(m);
        return;
    }
    if (fileSize(dest) == srcSize)
        return;                              // already installed and up to date

    if (CopyFileA(src.c_str(), dest.c_str(), FALSE))
    {
        ::DebugLog("Crit mod: installed an effect file (restart Kenshi once to see it)");
    }
    else
    {
        char m[900];
        _snprintf(m, sizeof(m), "Crit mod: could not copy to %s (Windows error %lu)",
            dest.c_str(), GetLastError());
        m[sizeof(m) - 1] = 0;
        ::DebugLog(m);
    }
}

static void installEffectFiles()
{
    char buf[MAX_PATH];
    HMODULE hMod = NULL;
    if (!GetModuleHandleExA(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS |
        GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT, (LPCSTR)&installEffectFiles, &hMod))
        return;
    GetModuleFileNameA(hMod, buf, MAX_PATH);
    std::string modDir = dirOf(buf);          // the folder this DLL sits in

    GetModuleFileNameA(NULL, buf, MAX_PATH);
    std::string kenshiDir = dirOf(buf);       // the folder kenshi_x64.exe sits in
    if (!dirExists(kenshiDir + "data\\particles\\scripts"))
        kenshiDir = parentDir(kenshiDir);     // RE_Kenshi runs from a subfolder

    installOne(modDir, kenshiDir, "system black_flash.pu.install",
        "data\\particles\\scripts\\system black_flash.pu");
    installOne(modDir, kenshiDir, "crit_black_lightning.material.install",
        "data\\particles\\materials\\crit_black_lightning.material");
    installOne(modDir, kenshiDir, "crit_black_streak.png.install",
        "data\\particles\\textures\\crit_black_streak.png");
}

// --- Plugin entry point ---
__declspec(dllexport) void startPlugin()
{
    installEffectFiles();
    InitializeCriticalSection(&sparkLock);
    srand((unsigned int)time(NULL));

    if (KenshiLib::AddHook(
        KenshiLib::GetRealAddress(&CharacterHuman::_NV_hitByMeleeAttack),
        hitByMeleeAttack_hook,
        &hitByMeleeAttack_orig) != KenshiLib::SUCCESS)
    {
        ::DebugLog("Crit mod: FAILED to hook hitByMeleeAttack");
    }
    else
    {
        ::DebugLog("Crit mod: loaded successfully");
    }

    if (KenshiLib::AddHook(
        KenshiLib::GetRealAddress(&GameWorld::_NV_mainLoop_GPUSensitiveStuff),
        mainLoop_hook,
        &mainLoop_orig) != KenshiLib::SUCCESS)
    {
        ::DebugLog("Crit mod: FAILED to hook main loop");
    }
}