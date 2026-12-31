/*
 * mod-tofu-spell-fixes: class spells do what their tooltips say.
 *
 * Three mechanisms, by what a spell needs:
 * - TofuSpellData changes the loaded SpellInfo (masks, schools, auras) after the core's own corrections.
 * - Spell and aura scripts, bound by spell_script_names rows in the server's custom SQL. Where a script replaces one of the core's, the same SQL removes the core's row.
 * - TofuSpellDamage and TofuCatModel are unit hooks, for parts of the core that have no spell script hook.
 *
 * Helper spells 900120 to 900123 are passive server-only spell_dbc rows from the same SQL.
 */

#include "GameTime.h"
#include "GlobalScript.h"
#include "Item.h"
#include "Pet.h"
#include "Player.h"
#include "ScriptMgr.h"
#include "SpellAuraEffects.h"
#include "SpellAuras.h"
#include "SpellHistory.h"
#include "SpellInfo.h"
#include "SpellMgr.h"
#include "SpellScript.h"
#include "SpellScriptLoader.h"
#include "UnitScript.h"
#include <algorithm>
#include <vector>

namespace
{
    enum TofuSpells : uint32
    {
        // Helpers
        SPELL_AIMED_SHOT_CRIT            = 900120,
        SPELL_FLASH_HEAL_CRIT            = 900121,
        SPELL_KEEP_DEADLY_POISON         = 900122,
        SPELL_FEL_ARMOR_HEALING          = 900123,

        // Paladin
        SPELL_FANATICISM_R1              = 31879,
        SPELL_RIGHTEOUS_FURY             = 25780,

        // Hunter
        SPELL_FOCUSED_FIRE_R1            = 35029,
        SPELL_FOCUSED_FIRE_R2            = 35030,
        SPELL_KILL_COMMAND_CRIT_R1       = 60110,
        SPELL_KILL_COMMAND_CRIT_R2       = 60113,
        SPELL_TRUESHOT_AURA              = 19506,
        SPELL_GLYPH_OF_TRUESHOT_AURA     = 56842,
        SPELL_THRILL_OF_THE_HUNT_MANA    = 34720,
        SPELL_HUNTER_VS_WILD_R1          = 56339,

        // Rogue
        SPELL_GLYPH_OF_ENVENOM           = 64199,
        SPELL_MASTER_POISONER_R1         = 31226,

        // Priest
        SPELL_IMPROVED_FLASH_HEAL_R1     = 63504,
        SPELL_BLESSED_RECOVERY_R1        = 27813,

        // Shaman
        SPELL_EARTH_SHIELD_HEAL          = 379,
        SPELL_BLESSING_OF_ETERNALS_R1    = 51554,
        SPELL_GLYPH_OF_EARTHLIVING       = 55439,
        SPELL_HEALING_STREAM_HEAL        = 52042,
        SPELL_LIGHTNING_OVERLOAD_LB      = 45284,
        SPELL_LIGHTNING_OVERLOAD_CL      = 45297,
        SPELL_WINDFURY_WEAPON_R1         = 8232,
        SPELL_WINDFURY_ATTACK_MH         = 25504,
        SPELL_WINDFURY_ATTACK_OH         = 33750,

        // Warlock
        SPELL_LIFE_TAP_ENERGIZE          = 31818,
        SPELL_LIFE_TAP_ENERGIZE_PET      = 32553,
        SPELL_SOUL_SIPHON_R1             = 17804,
        SPELL_FIRE_AND_BRIMSTONE_R1      = 47266,
        SPELL_IMPROVED_HEALTH_FUNNEL_R1  = 18703,

        // Druid
        SPELL_CAT_FORM                   = 768,
        SPELL_GLYPH_OF_THE_FOREST_LYNX   = 58133
    };

    constexpr uint32 DISPLAY_SPRINGPAW_LYNX = 15506;

    constexpr uint32 CATEGORY_FROST_TRAPS = 411;
    constexpr uint32 CATEGORY_SNAKE_TRAP = 1249;
    constexpr uint32 HUNTER_FLAG_BLACK_ARROW = 0x08000000;     // SpellFamilyFlags[1]
    constexpr uint32 HUNTER_FLAG_MULTI_SHOT = 0x00001000;      // SpellFamilyFlags[0]
    constexpr uint32 HUNTER_FLAG_VOLLEY = 0x00002000;          // SpellFamilyFlags[0]
    constexpr uint32 HUNTER_FLAG_EXPLOSIVE_SHOT = 0x00000200;  // SpellFamilyFlags[2], the damage spell

    constexpr uint32 WARLOCK_FLAG_IMMOLATE = 0x00000004;       // SpellFamilyFlags[0]
    constexpr uint32 WARLOCK_FLAG_HEALTH_FUNNEL = 0x01000000;  // SpellFamilyFlags[0]
    constexpr uint32 WARLOCK_FLAG_INCINERATE_CHAOS = 0x00020040; // SpellFamilyFlags[1]
    constexpr uint32 WARLOCK_ICON_IMPROVED_LIFE_TAP = 208;
    constexpr uint32 WARLOCK_ICON_MANA_FEED = 1982;

    constexpr int32 PET_HAPPINESS_ON_DISMISS = 50000;          // shown as 50
}

// Changes to spell data. Runs once per spell at startup, after SpellInfoCorrections.
class TofuSpellData : public GlobalScript
{
public:
    TofuSpellData() : GlobalScript("TofuSpellData", { GLOBALHOOK_ON_LOAD_SPELL_CUSTOM_ATTR }) { }

    void OnLoadSpellCustomAttr(SpellInfo* spell) override
    {
        SpellEffectInfo& first = spell->Effects[EFFECT_0];
        SpellEffectInfo& second = spell->Effects[EFFECT_1];
        SpellEffectInfo& third = spell->Effects[EFFECT_2];

        switch (spell->Id)
        {
            // Blessed Life: halves the hit that rolls it (spell_tofu_blessed_life), not the next one.
            case 31828:
            case 31829:
            case 31830:
                first.ApplyAuraName = SPELL_AURA_SCHOOL_ABSORB;
                first.MiscValue = SPELL_SCHOOL_MASK_ALL;
                first.TriggerSpell = 0;
                spell->ProcFlags = 0;
                break;
            // Black Arrow: +6% to every hunter spell, not only to shots. White hits and other spells: TofuSpellDamage.
            case 3674:
            case 63668:
            case 63669:
            case 63670:
            case 63671:
            case 63672:
                second.SpellClassMask = flag96();
                break;
            // Marked for Death: Volley and Explosive Shot are shots too.
            case 53241:
            case 53243:
            case 53244:
            case 53245:
            case 53246:
                first.SpellClassMask |= flag96(HUNTER_FLAG_VOLLEY, 0, HUNTER_FLAG_EXPLOSIVE_SHOT);
                break;
            // Roar of Sacrifice: the core gives its split no school and 127 as its amount.
            case 53480:
                second.MiscValue = SPELL_SCHOOL_MASK_ALL;
                second.DieSides = 1;
                second.BasePoints = 19;
                break;
            // Master Poisoner: spell_tofu_envenom rolls its chance, so the core must not find it by its icon.
            case 31226:
            case 31227:
            case 58410:
                spell->SpellIconID = 1;
                break;
            // Renewed Hope: Flash Heal.
            case 57470:
            case 57472:
                first.SpellClassMask |= flag96(0x800, 0, 0);
                break;
            // Vicious Strikes: Plague Strike and Scourge Strike, not Death Strike.
            case 51745:
            case 51746:
                second.SpellClassMask[0] &= ~0x10u;
                break;
            // Glyph of Death and Decay: spell_dk_death_and_decay applies it to every tick; without the modifier it counts once.
            case 58629:
                first.ApplyAuraName = SPELL_AURA_DUMMY;
                break;
            // Demonic Pact: the warlock's own bonus covers every spell school.
            case 47236:
            case 47237:
            case 47238:
            case 47239:
            case 47240:
                third.MiscValue = SPELL_SCHOOL_MASK_MAGIC;
                break;
            // Chaos Bolt: no partial resists.
            case 50796:
            case 59170:
            case 59171:
            case 59172:
                spell->AttributesEx4 |= SPELL_ATTR4_NO_CAST_LOG;
                break;
            // Fire and Brimstone: only the warlock's own Immolate (TofuSpellDamage). The core looks for the talent by its icon.
            case 47266:
            case 47267:
            case 47268:
            case 47269:
            case 47270:
                spell->SpellIconID = 1;
                break;
            // Soul Siphon: only the warlock's own effects, each once (TofuSpellDamage). The core looks for its misc value.
            case 17804:
            case 17805:
                second.MiscValue = 0;
                break;
            // Master Shapeshifter in Moonkin Form: every spell school.
            case 48421:
                first.MiscValue = SPELL_SCHOOL_MASK_MAGIC;
                break;
            // Wild Growth: a healing spell, so not in Moonkin Form.
            case 48438:
            case 53248:
            case 53249:
            case 53251:
                spell->StancesNot |= UI64LIT(1) << (FORM_MOONKIN - 1);
                break;
            // Enchant Cloak - Dodge, Enchant Ring - Spellpower: a level 35 or higher item.
            case 25086:
            case 27924:
                spell->BaseLevel = 35;
                spell->AttributesEx2 &= ~SPELL_ATTR2_ALLOW_LOW_LEVEL_BUFF;
                break;
            default:
                break;
        }
    }
};

// Damage rules of the core that have no spell script hook. The core calls DealDamage on every unit script, without a hook flag.
class TofuSpellDamage : public UnitScript
{
public:
    // The damage after a change by pct percent, which may be negative.
    static uint32 Changed(uint32 damage, int32 pct)
    {
        return uint32(std::max<int64>(0, int64(damage) + int64(damage) * pct / 100));
    }

    TofuSpellDamage() : UnitScript("TofuSpellDamage", true, { UNITHOOK_MODIFY_MELEE_DAMAGE, UNITHOOK_MODIFY_SPELL_DAMAGE_TAKEN, UNITHOOK_MODIFY_PERIODIC_DAMAGE_AURAS_TICK }) { }

    // Black Arrow: the bonus for what the aura itself does not reach. Its mask only takes hunter spells, Auto Shot included.
    static int32 BlackArrowBonus(Unit const* target, Unit const* attacker)
    {
        if (!target || !attacker || !attacker->IsPlayer() || !attacker->IsClass(CLASS_HUNTER))
            return 0;

        for (AuraEffect const* effect : target->GetAuraEffectsByType(SPELL_AURA_MOD_DAMAGE_FROM_CASTER))
            if (effect->GetCasterGUID() == attacker->GetGUID() && effect->GetSpellInfo()->SpellFamilyName == SPELLFAMILY_HUNTER && effect->GetSpellInfo()->SpellFamilyFlags[1] & HUNTER_FLAG_BLACK_ARROW)
                return effect->GetAmount();

        return 0;
    }

    // Black Arrow: the hunter's white melee hits.
    void ModifyMeleeDamage(Unit* target, Unit* attacker, uint32& damage) override
    {
        damage = Changed(damage, BlackArrowBonus(target, attacker));
    }

    // Black Arrow: item effects and other spells outside the hunter family. Fire and Brimstone: Incinerate and Chaos Bolt on a target with the warlock's own Immolate.
    void ModifySpellDamageTaken(Unit* target, Unit* attacker, int32& damage, SpellInfo const* spellInfo) override
    {
        if (spellInfo && spellInfo->SpellFamilyName != SPELLFAMILY_HUNTER && damage > 0)
            damage = int32(Changed(uint32(damage), BlackArrowBonus(target, attacker)));

        if (!target || !attacker || !spellInfo || spellInfo->SpellFamilyName != SPELLFAMILY_WARLOCK || !(spellInfo->SpellFamilyFlags[1] & WARLOCK_FLAG_INCINERATE_CHAOS))
            return;

        AuraEffect const* talent = attacker->GetAuraEffectOfRankedSpell(SPELL_FIRE_AND_BRIMSTONE_R1, EFFECT_0);
        if (talent && target->GetAuraEffect(SPELL_AURA_PERIODIC_DAMAGE, SPELLFAMILY_WARLOCK, WARLOCK_FLAG_IMMOLATE, 0, 0, attacker->GetGUID()))
            AddPct(damage, talent->GetAmount());
    }

    // Soul Siphon: Drain Life and Drain Soul, for each of the warlock's own Affliction effects on the target.
    void ModifyPeriodicDamageAurasTick(Unit* target, Unit* attacker, uint32& damage, SpellInfo const* spellInfo) override
    {
        if (!target || !attacker || !spellInfo || spellInfo->SpellFamilyName != SPELLFAMILY_WARLOCK)
            return;

        AuraEffect const* talent = attacker->GetAuraEffectOfRankedSpell(SPELL_SOUL_SIPHON_R1, EFFECT_1);
        if (!talent || !talent->IsAffectedOnSpell(spellInfo))
            return;

        int32 const step = talent->GetSpellInfo()->Effects[EFFECT_0].CalcValue(attacker);
        int32 bonus = 0;
        for (auto const& pair : target->GetAppliedAuras())
        {
            Aura const* aura = pair.second->GetBase();
            SpellInfo const* info = aura->GetSpellInfo();
            if (aura->GetCasterGUID() == attacker->GetGUID() && info->SpellFamilyName == SPELLFAMILY_WARLOCK && (info->SpellFamilyFlags[1] & 0x0004071B || info->SpellFamilyFlags[0] & 0x8044C402))
                bonus += step;
        }

        damage = Changed(damage, std::min(bonus, talent->GetAmount()));
    }

    // Improved Health Funnel: the health cost per second. The first cost is a spell cost, which the talent already lowers.
    uint32 DealDamage(Unit* attacker, Unit* victim, uint32 damage, DamageEffectType damageType) override
    {
        if (damageType != SELF_DAMAGE || !attacker || attacker != victim || !attacker->IsClass(CLASS_WARLOCK))
            return damage;

        Spell const* channel = attacker->GetCurrentSpell(CURRENT_CHANNELED_SPELL);
        if (!channel || channel->GetSpellInfo()->SpellFamilyName != SPELLFAMILY_WARLOCK || !(channel->GetSpellInfo()->SpellFamilyFlags[0] & WARLOCK_FLAG_HEALTH_FUNNEL))
            return damage;

        if (AuraEffect const* talent = attacker->GetAuraEffectOfRankedSpell(SPELL_IMPROVED_HEALTH_FUNNEL_R1, EFFECT_1))
            damage = Changed(damage, talent->GetAmount());

        return damage;
    }
};

// Glyph of the Forest Lynx: Cat Form looks like a lynx.
class TofuCatModel : public UnitScript
{
public:
    TofuCatModel() : UnitScript("TofuCatModel", true, { UNITHOOK_ON_DISPLAYID_CHANGE }) { }

    void OnDisplayIdChange(Unit* unit, uint32 displayId) override
    {
        if (displayId == DISPLAY_SPRINGPAW_LYNX || !unit->IsPlayer() || !unit->IsClass(CLASS_DRUID) || !unit->HasAura(SPELL_GLYPH_OF_THE_FOREST_LYNX))
            return;

        if (displayId == unit->GetModelForForm(FORM_CAT, SPELL_CAT_FORM))
            unit->SetDisplayId(DISPLAY_SPRINGPAW_LYNX);
    }
};

// -31879 - Fanaticism: no threat reduction under Righteous Fury.
class spell_tofu_fanaticism : public AuraScript
{
    PrepareAuraScript(spell_tofu_fanaticism);

    void CalculateAmount(AuraEffect const* /*aurEff*/, int32& amount, bool& canBeRecalculated)
    {
        canBeRecalculated = true;
        if (GetUnitOwner()->HasAura(SPELL_RIGHTEOUS_FURY))
            amount = 0;
    }

    void Register() override
    {
        DoEffectCalcAmount += AuraEffectCalcAmountFn(spell_tofu_fanaticism::CalculateAmount, EFFECT_1, SPELL_AURA_MOD_THREAT);
    }
};

// 25780 - Righteous Fury: Fanaticism follows it.
class spell_tofu_righteous_fury : public AuraScript
{
    PrepareAuraScript(spell_tofu_righteous_fury);

    void Refresh(AuraEffect const* /*aurEff*/, AuraEffectHandleModes /*mode*/)
    {
        if (AuraEffect* fanaticism = GetTarget()->GetAuraEffectOfRankedSpell(SPELL_FANATICISM_R1, EFFECT_1))
            fanaticism->RecalculateAmount();
    }

    void Register() override
    {
        AfterEffectApply += AuraEffectApplyFn(spell_tofu_righteous_fury::Refresh, EFFECT_0, SPELL_AURA_MOD_THREAT, AURA_EFFECT_HANDLE_REAL);
        AfterEffectRemove += AuraEffectRemoveFn(spell_tofu_righteous_fury::Refresh, EFFECT_0, SPELL_AURA_MOD_THREAT, AURA_EFFECT_HANDLE_REAL);
    }
};

// -31828 - Blessed Life: a chance to take half damage from an attack.
class spell_tofu_blessed_life : public AuraScript
{
    PrepareAuraScript(spell_tofu_blessed_life);

    void CalculateAmount(AuraEffect const* /*aurEff*/, int32& amount, bool& /*canBeRecalculated*/)
    {
        amount = -1; // no limit; Absorb decides
    }

    void Absorb(AuraEffect* /*aurEff*/, DamageInfo& dmgInfo, uint32& absorbAmount)
    {
        absorbAmount = 0;
        if (dmgInfo.GetAttacker() && dmgInfo.GetAttacker() != GetTarget() && roll_chance_i(GetSpellInfo()->ProcChance))
            absorbAmount = CalculatePct(dmgInfo.GetDamage(), 50);
    }

    void Register() override
    {
        DoEffectCalcAmount += AuraEffectCalcAmountFn(spell_tofu_blessed_life::CalculateAmount, EFFECT_0, SPELL_AURA_SCHOOL_ABSORB);
        OnEffectAbsorb += AuraEffectAbsorbFn(spell_tofu_blessed_life::Absorb, EFFECT_0);
    }
};

// Black Arrow and every trap: Black Arrow shares its cooldown with all of them. The core's categories already join it with Immolation and Explosive Trap.
class spell_tofu_trap_cooldown : public SpellScript
{
    PrepareSpellScript(spell_tofu_trap_cooldown);

    bool Load() override
    {
        return GetCaster()->IsPlayer();
    }

    static bool IsBlackArrow(SpellInfo const* spellInfo)
    {
        return spellInfo->SpellFamilyName == SPELLFAMILY_HUNTER && spellInfo->SpellFamilyFlags[1] & HUNTER_FLAG_BLACK_ARROW;
    }

    static bool IsOtherTrap(SpellInfo const* spellInfo)
    {
        return spellInfo->SpellFamilyName == SPELLFAMILY_HUNTER && (spellInfo->GetCategory() == CATEGORY_FROST_TRAPS || spellInfo->GetCategory() == CATEGORY_SNAKE_TRAP);
    }

    void ShareCooldown()
    {
        Player* caster = GetCaster()->ToPlayer();
        SpellHistory* history = caster->GetSpellHistory();
        uint32 const duration = history->GetRemainingCooldown(GetSpellInfo());
        if (!duration)
            return;

        bool const blackArrow = IsBlackArrow(GetSpellInfo());
        if (!blackArrow && !IsOtherTrap(GetSpellInfo()))
            return;

        std::vector<uint32> spells;
        for (auto const& pair : caster->GetSpellMap())
        {
            if (pair.second->State == PLAYERSPELL_REMOVED || !pair.second->Active)
                continue;

            SpellInfo const* known = sSpellMgr->GetSpellInfo(pair.first);
            if (known && (blackArrow ? IsOtherTrap(known) : IsBlackArrow(known)) && history->GetRemainingCooldown(known) < duration)
                spells.push_back(pair.first);
        }

        for (uint32 spellId : spells)
        {
            history->AddCooldown(spellId, 0, Milliseconds(duration));

            WorldPacket data;
            caster->BuildCooldownPacket(data, SPELL_COOLDOWN_FLAG_NONE, spellId, duration);
            caster->SendDirectMessage(&data);
        }
    }

    void Register() override
    {
        AfterCast += SpellCastFn(spell_tofu_trap_cooldown::ShareCooldown);
    }
};

// 58914 - Kill Command (pet): Focused Fire gives the pet's special abilities critical strike chance while it lasts. The modifier sits on the hunter, whose modifiers a pet's spells use.
class spell_tofu_focused_fire : public AuraScript
{
    PrepareAuraScript(spell_tofu_focused_fire);

    void Apply(AuraEffect const* /*aurEff*/, AuraEffectHandleModes /*mode*/)
    {
        Unit* owner = GetTarget()->GetOwner();
        if (!owner)
            return;

        if (owner->HasAura(SPELL_FOCUSED_FIRE_R2))
            owner->CastSpell(owner, SPELL_KILL_COMMAND_CRIT_R2, true);
        else if (owner->HasAura(SPELL_FOCUSED_FIRE_R1))
            owner->CastSpell(owner, SPELL_KILL_COMMAND_CRIT_R1, true);
    }

    void Remove(AuraEffect const* /*aurEff*/, AuraEffectHandleModes /*mode*/)
    {
        if (Unit* owner = GetTarget()->GetOwner())
        {
            owner->RemoveAurasDueToSpell(SPELL_KILL_COMMAND_CRIT_R1);
            owner->RemoveAurasDueToSpell(SPELL_KILL_COMMAND_CRIT_R2);
        }
    }

    void Register() override
    {
        AfterEffectApply += AuraEffectApplyFn(spell_tofu_focused_fire::Apply, EFFECT_0, SPELL_AURA_DUMMY, AURA_EFFECT_HANDLE_REAL);
        AfterEffectRemove += AuraEffectRemoveFn(spell_tofu_focused_fire::Remove, EFFECT_0, SPELL_AURA_DUMMY, AURA_EFFECT_HANDLE_REAL);
    }
};

// 19506 - Trueshot Aura: the glyph's critical strike chance for Aimed Shot.
class spell_tofu_trueshot_aura : public AuraScript
{
    PrepareAuraScript(spell_tofu_trueshot_aura);

    void Apply(AuraEffect const* /*aurEff*/, AuraEffectHandleModes /*mode*/)
    {
        Unit* target = GetTarget();
        if (target->GetGUID() == GetCasterGUID() && target->HasAura(SPELL_GLYPH_OF_TRUESHOT_AURA))
            target->CastSpell(target, SPELL_AIMED_SHOT_CRIT, true);
    }

    void Remove(AuraEffect const* /*aurEff*/, AuraEffectHandleModes /*mode*/)
    {
        if (GetTarget()->GetGUID() == GetCasterGUID())
            GetTarget()->RemoveAurasDueToSpell(SPELL_AIMED_SHOT_CRIT);
    }

    void Register() override
    {
        AfterEffectApply += AuraEffectApplyFn(spell_tofu_trueshot_aura::Apply, EFFECT_0, SPELL_AURA_MOD_RANGED_ATTACK_POWER_PCT, AURA_EFFECT_HANDLE_REAL);
        AfterEffectRemove += AuraEffectRemoveFn(spell_tofu_trueshot_aura::Remove, EFFECT_0, SPELL_AURA_MOD_RANGED_ATTACK_POWER_PCT, AURA_EFFECT_HANDLE_REAL);
    }
};

// 56842 - Glyph of Trueshot Aura: put in or taken out while the aura is up.
class spell_tofu_glyph_of_trueshot_aura : public AuraScript
{
    PrepareAuraScript(spell_tofu_glyph_of_trueshot_aura);

    void Apply(AuraEffect const* /*aurEff*/, AuraEffectHandleModes /*mode*/)
    {
        Unit* target = GetTarget();
        if (target->HasAura(SPELL_TRUESHOT_AURA, target->GetGUID()))
            target->CastSpell(target, SPELL_AIMED_SHOT_CRIT, true);
    }

    void Remove(AuraEffect const* /*aurEff*/, AuraEffectHandleModes /*mode*/)
    {
        GetTarget()->RemoveAurasDueToSpell(SPELL_AIMED_SHOT_CRIT);
    }

    void Register() override
    {
        AfterEffectApply += AuraEffectApplyFn(spell_tofu_glyph_of_trueshot_aura::Apply, EFFECT_0, SPELL_AURA_DUMMY, AURA_EFFECT_HANDLE_REAL);
        AfterEffectRemove += AuraEffectRemoveFn(spell_tofu_glyph_of_trueshot_aura::Remove, EFFECT_0, SPELL_AURA_DUMMY, AURA_EFFECT_HANDLE_REAL);
    }
};

// 2641 - Dismiss Pet: 50 happiness. The core's power drain only reaches a pet's active power, which is focus.
class spell_tofu_dismiss_pet : public SpellScript
{
    PrepareSpellScript(spell_tofu_dismiss_pet);

    void HandleHappiness(SpellEffIndex /*effIndex*/)
    {
        Unit* target = GetHitUnit();
        if (target && target->IsPet() && target->ToPet()->getPetType() == HUNTER_PET)
            target->ModifyPower(POWER_HAPPINESS, -PET_HAPPINESS_ON_DISMISS);
    }

    void Register() override
    {
        OnEffectHitTarget += SpellEffectFn(spell_tofu_dismiss_pet::HandleHappiness, EFFECT_0, SPELL_EFFECT_POWER_DRAIN);
    }
};

// -34497 - Thrill of the Hunt, in place of spell_hun_thrill_of_the_hunt: any shot, Multi-Shot and Volley included, at most once per cast for those two. Each of Explosive Shot's three hits returns a third.
class spell_tofu_thrill_of_the_hunt : public AuraScript
{
    PrepareAuraScript(spell_tofu_thrill_of_the_hunt);

    bool Validate(SpellInfo const* /*spellInfo*/) override
    {
        return ValidateSpellInfo({ SPELL_THRILL_OF_THE_HUNT_MANA });
    }

    // Several targets, or several waves: true for the first critical hit of the cast.
    static bool FirstOfCast(int64& last, int64 length)
    {
        int64 const now = GameTime::GetGameTimeMS().count();
        if (now - last < length)
            return false;

        last = now;
        return true;
    }

    void HandleProc(AuraEffect const* aurEff, ProcEventInfo& eventInfo)
    {
        PreventDefaultAction();

        Player* caster = GetTarget()->ToPlayer();
        SpellInfo const* shot = eventInfo.GetSpellInfo();
        if (!caster || !shot)
            return;

        int32 share = 1;
        if (shot->SpellFamilyFlags[2] & HUNTER_FLAG_EXPLOSIVE_SHOT)
        {
            Unit* victim = eventInfo.GetActionTarget();
            AuraEffect const* shell = victim ? victim->GetAuraEffect(SPELL_AURA_PERIODIC_DUMMY, SPELLFAMILY_HUNTER, 0, 0x80000000, 0, caster->GetGUID()) : nullptr;
            if (!shell)
                return;

            shot = shell->GetSpellInfo();
            share = 3;
        }
        else if (shot->SpellFamilyFlags[0] & HUNTER_FLAG_VOLLEY)
        {
            // The waves are free; the channel has the cost.
            Spell* channel = caster->GetCurrentSpell(CURRENT_CHANNELED_SPELL);
            if (!channel || !(channel->GetSpellInfo()->SpellFamilyFlags[0] & HUNTER_FLAG_VOLLEY))
                return;

            // A channel's timer only runs down, so more time left than at the last refund means a new cast.
            int64 const now = GameTime::GetGameTimeMS().count();
            int32 const left = channel->GetCastTimeRemaining();
            if (now - _lastVolley < channel->GetSpellInfo()->GetDuration() && left <= _volleyLeft)
                return;

            _lastVolley = now;
            _volleyLeft = left;
            shot = channel->GetSpellInfo();
        }
        else if (shot->SpellFamilyFlags[0] & HUNTER_FLAG_MULTI_SHOT && !FirstOfCast(_lastMultiShot, IN_MILLISECONDS))
            return;

        int32 const cost = shot->ManaCost + int32(CalculatePct(caster->GetCreateMana(), shot->ManaCostPercentage));
        int32 const mana = cost * 4 / 10 / share;
        if (mana <= 0)
            return;

        // The refund must not use up a charge of Lock and Load.
        Spell* spell = caster->m_spellModTakingSpell;
        if (spell)
            caster->SetSpellModTakingSpell(spell, false);

        caster->CastCustomSpell(SPELL_THRILL_OF_THE_HUNT_MANA, SPELLVALUE_BASE_POINT0, mana, caster, true, nullptr, aurEff);

        if (spell)
            caster->SetSpellModTakingSpell(spell, true);
    }

    void Register() override
    {
        OnEffectProc += AuraEffectProcFn(spell_tofu_thrill_of_the_hunt::HandleProc, EFFECT_0, SPELL_AURA_DUMMY);
    }

private:
    int64 _lastMultiShot = 0;
    int64 _lastVolley = 0;
    int32 _volleyLeft = 0;
};

// 34902 - Hunter Pet Scaling 01, beside spell_hun_generic_scaling: with Hunter vs. Wild the pet's attack power rises by the full 10, 20, or 30% of the hunter's Stamina. The core gives it the pet's share of ranged attack power twice.
class spell_tofu_hunter_vs_wild : public AuraScript
{
    PrepareAuraScript(spell_tofu_hunter_vs_wild);

    void CalculateAmount(AuraEffect const* /*aurEff*/, int32& amount, bool& /*canBeRecalculated*/)
    {
        Unit* pet = GetUnitOwner();
        Unit* owner = pet->GetOwner();
        AuraEffect const* talent = owner ? owner->GetAuraEffectOfRankedSpell(SPELL_HUNTER_VS_WILD_R1, EFFECT_0) : nullptr;
        if (!talent)
            return;

        float share = 22.0f;
        if (AuraEffect const* wildHunt = pet->GetDummyAuraEffect(SPELLFAMILY_PET, 3748, EFFECT_1))
            AddPct(share, wildHunt->GetAmount());

        // Both shares the core already added: the bonus inside the hunter's ranged attack power, and the bonus on top.
        float const bonus = CalculatePct(owner->GetStat(STAT_STAMINA), talent->GetAmount());
        float const inherited = CalculatePct(bonus * (1.0f + owner->GetPctModifierValue(UNIT_MOD_ATTACK_POWER_RANGED, TOTAL_PCT)), share);
        amount += int32(bonus - inherited);
    }

    void Register() override
    {
        DoEffectCalcAmount += AuraEffectCalcAmountFn(spell_tofu_hunter_vs_wild::CalculateAmount, EFFECT_ALL, SPELL_AURA_MOD_ATTACK_POWER);
    }
};

// -32645 - Envenom: Glyph of Envenom keeps Deadly Poison on the target; else Master Poisoner's chance. The core keeps the poison when it finds an aura with Master Poisoner's icon, which now only the helper has.
class spell_tofu_envenom : public SpellScript
{
    PrepareSpellScript(spell_tofu_envenom);

    bool Load() override
    {
        return GetCaster()->IsPlayer();
    }

    // Not BeforeCast: a cast can still fail after it, and AfterCast would not run.
    void OnEnvenom()
    {
        Unit* caster = GetCaster();
        int32 chance = 0;
        if (caster->HasAura(SPELL_GLYPH_OF_ENVENOM))
            chance = 100;
        else if (AuraEffect const* talent = caster->GetAuraEffectOfRankedSpell(SPELL_MASTER_POISONER_R1, EFFECT_1))
            chance = talent->GetSpellInfo()->Effects[EFFECT_2].CalcValue(caster);

        if (chance && roll_chance_i(chance))
            caster->CastSpell(caster, SPELL_KEEP_DEADLY_POISON, true);
    }

    void AfterEnvenom()
    {
        GetCaster()->RemoveAurasDueToSpell(SPELL_KEEP_DEADLY_POISON);
    }

    void Register() override
    {
        OnCast += SpellCastFn(spell_tofu_envenom::OnEnvenom);
        AfterCast += SpellCastFn(spell_tofu_envenom::AfterEnvenom);
    }
};

// -2098 - Eviscerate: 3 to 7% of attack power per combo point. The core always adds 7%.
class spell_tofu_eviscerate : public SpellScript
{
    PrepareSpellScript(spell_tofu_eviscerate);

    bool Load() override
    {
        return GetCaster()->IsPlayer();
    }

    void CalcDamage(SpellEffIndex /*effIndex*/)
    {
        Player* caster = GetCaster()->ToPlayer();
        float const less = 0.04f * float(rand_norm());
        SetEffectValue(GetEffectValue() - int32(caster->GetTotalAttackPowerValue(BASE_ATTACK) * caster->GetComboPoints() * less));
    }

    void Register() override
    {
        OnEffectLaunchTarget += SpellEffectFn(spell_tofu_eviscerate::CalcDamage, EFFECT_0, SPELL_EFFECT_SCHOOL_DAMAGE);
    }
};

// -2061 - Flash Heal: Improved Flash Heal's critical strike chance on a target at or below 50% health.
class spell_tofu_flash_heal : public SpellScript
{
    PrepareSpellScript(spell_tofu_flash_heal);

    // Not BeforeCast: a cast can still fail after it, and AfterCast would not run.
    void OnHeal()
    {
        Unit* caster = GetCaster();
        Unit* target = GetExplTargetUnit();
        if (!target)
            target = caster;

        AuraEffect const* talent = caster->GetAuraEffectOfRankedSpell(SPELL_IMPROVED_FLASH_HEAL_R1, EFFECT_0);
        if (!talent || target->HealthAbovePct(50))
            return;

        caster->CastCustomSpell(SPELL_FLASH_HEAL_CRIT, SPELLVALUE_BASE_POINT0, talent->GetAmount(), caster, true);
    }

    void AfterHeal()
    {
        GetCaster()->RemoveAurasDueToSpell(SPELL_FLASH_HEAL_CRIT);
    }

    void Register() override
    {
        OnCast += SpellCastFn(spell_tofu_flash_heal::OnHeal);
        AfterCast += SpellCastFn(spell_tofu_flash_heal::AfterHeal);
    }
};

// -27811 - Blessed Recovery, in place of spell_pri_blessed_recovery: a new critical hit adds to what the running heal still has to give.
class spell_tofu_blessed_recovery : public AuraScript
{
    PrepareAuraScript(spell_tofu_blessed_recovery);

    bool Validate(SpellInfo const* /*spellInfo*/) override
    {
        return ValidateSpellInfo({ SPELL_BLESSED_RECOVERY_R1 });
    }

    void HandleProc(AuraEffect const* aurEff, ProcEventInfo& eventInfo)
    {
        PreventDefaultAction();

        DamageInfo* damageInfo = eventInfo.GetDamageInfo();
        Unit* target = eventInfo.GetActionTarget();
        if (!damageInfo || !damageInfo->GetDamage() || !target)
            return;

        uint32 const heal = sSpellMgr->GetSpellWithRank(SPELL_BLESSED_RECOVERY_R1, aurEff->GetSpellInfo()->GetRank());
        SpellInfo const* healInfo = sSpellMgr->GetSpellInfo(heal);
        if (!healInfo || !healInfo->GetMaxTicks())
            return;

        int32 const perTick = CalculatePct(int32(damageInfo->GetDamage()), aurEff->GetAmount()) / int32(healInfo->GetMaxTicks());
        target->CastDelayedSpellWithPeriodicAmount(target, heal, SPELL_AURA_PERIODIC_HEAL, perTick);
    }

    void Register() override
    {
        OnEffectProc += AuraEffectProcFn(spell_tofu_blessed_recovery::HandleProc, EFFECT_0, SPELL_AURA_PROC_TRIGGER_SPELL);
    }
};

// 42650 - Army of the Dead: damage taken falls by the death knight's Dodge plus Parry chance.
class spell_tofu_army_of_the_dead : public AuraScript
{
    PrepareAuraScript(spell_tofu_army_of_the_dead);

    void CalculateAmount(AuraEffect const* /*aurEff*/, int32& amount, bool& /*canBeRecalculated*/)
    {
        if (Player* player = GetUnitOwner()->ToPlayer())
            amount = -std::min(100, int32(player->GetFloatValue(PLAYER_DODGE_PERCENTAGE) + player->GetFloatValue(PLAYER_PARRY_PERCENTAGE)));
    }

    void Register() override
    {
        DoEffectCalcAmount += AuraEffectCalcAmountFn(spell_tofu_army_of_the_dead::CalculateAmount, EFFECT_1, SPELL_AURA_MOD_DAMAGE_PERCENT_TAKEN);
    }
};

// 56903 - Lichflame (Rune of Lichbane): double damage to Undead.
class spell_tofu_lichflame : public SpellScript
{
    PrepareSpellScript(spell_tofu_lichflame);

    void HandleHit()
    {
        if (GetHitUnit() && GetHitUnit()->GetCreatureType() == CREATURE_TYPE_UNDEAD)
            SetHitDamage(GetHitDamage() * 2);
    }

    void Register() override
    {
        OnHit += SpellHitFn(spell_tofu_lichflame::HandleHit);
    }
};

// 33757 - Windfury Weapon (Passive), in place of spell_sha_windfury_weapon: the attack power of the rank on the weapon. Attack power adds its value / 14 damage per second of weapon speed.
class spell_tofu_windfury_weapon : public AuraScript
{
    PrepareAuraScript(spell_tofu_windfury_weapon);

    bool Validate(SpellInfo const* /*spellInfo*/) override
    {
        return ValidateSpellInfo({ SPELL_WINDFURY_WEAPON_R1, SPELL_WINDFURY_ATTACK_MH, SPELL_WINDFURY_ATTACK_OH });
    }

    // The rank whose enchantment is on the weapon.
    static SpellInfo const* RankOnWeapon(Item const* item)
    {
        uint32 const enchantment = item->GetEnchantmentId(TEMP_ENCHANTMENT_SLOT);
        for (SpellInfo const* rank = sSpellMgr->GetSpellInfo(SPELL_WINDFURY_WEAPON_R1); rank; rank = rank->GetNextRankSpell())
            if (uint32(rank->Effects[EFFECT_0].MiscValue) == enchantment)
                return rank;

        return nullptr;
    }

    bool CheckProc(ProcEventInfo& eventInfo)
    {
        Player* player = eventInfo.GetActor() ? eventInfo.GetActor()->ToPlayer() : nullptr;
        if (!player)
            return false;

        Item* item = player->GetItemByGuid(GetAura()->GetCastItemGUID());
        if (!item || !item->IsEquipped())
            return false;

        WeaponAttackType const attackType = Player::GetAttackBySlot(item->GetSlot());
        if (attackType == BASE_ATTACK)
            return (eventInfo.GetTypeMask() & PROC_FLAG_DONE_MAINHAND_ATTACK) != 0;

        return attackType == OFF_ATTACK && (eventInfo.GetTypeMask() & PROC_FLAG_DONE_OFFHAND_ATTACK);
    }

    void HandleProc(AuraEffect const* aurEff, ProcEventInfo& eventInfo)
    {
        PreventDefaultAction();

        Player* player = eventInfo.GetActor()->ToPlayer();
        Unit* target = eventInfo.GetActionTarget();
        Item* item = player ? player->GetItemByGuid(GetAura()->GetCastItemGUID()) : nullptr;
        SpellInfo const* rank = item ? RankOnWeapon(item) : nullptr;
        if (!target || !rank)
            return;

        bool const mainHand = item->GetSlot() == EQUIPMENT_SLOT_MAINHAND;
        int32 const attackPower = rank->Effects[EFFECT_1].CalcValue(player);
        int32 const bonus = int32(attackPower / 14.0f * player->GetAttackTime(mainHand ? BASE_ATTACK : OFF_ATTACK) / float(IN_MILLISECONDS));

        uint32 const attack = mainHand ? SPELL_WINDFURY_ATTACK_MH : SPELL_WINDFURY_ATTACK_OH;
        player->CastCustomSpell(attack, SPELLVALUE_BASE_POINT0, bonus, target, true, item, aurEff);
        player->CastCustomSpell(attack, SPELLVALUE_BASE_POINT0, bonus, target, true, item, aurEff);
    }

    void Register() override
    {
        DoCheckProc += AuraCheckProcFn(spell_tofu_windfury_weapon::CheckProc);
        OnEffectProc += AuraEffectProcFn(spell_tofu_windfury_weapon::HandleProc, EFFECT_0, SPELL_AURA_DUMMY);
    }
};

// -51940 - Earthliving Weapon (Passive), in place of spell_sha_earthliving_weapon: 20%, and 5% more with the glyph.
class spell_tofu_earthliving_weapon : public AuraScript
{
    PrepareAuraScript(spell_tofu_earthliving_weapon);

    bool CheckProc(ProcEventInfo& eventInfo)
    {
        Unit* caster = eventInfo.GetActor();
        Unit* target = eventInfo.GetProcTarget();
        if (!caster || !target)
            return false;

        if (SpellInfo const* spellInfo = eventInfo.GetSpellInfo())
            if (spellInfo->Id == SPELL_EARTH_SHIELD_HEAL)
                return false;

        int32 chance = 20;
        if (AuraEffect const* glyph = caster->GetAuraEffect(SPELL_GLYPH_OF_EARTHLIVING, EFFECT_0))
            chance += glyph->GetAmount();

        if (AuraEffect const* talent = caster->GetAuraEffectOfRankedSpell(SPELL_BLESSING_OF_ETERNALS_R1, EFFECT_1, caster->GetGUID()))
            if (target->HasAuraState(AURA_STATE_HEALTHLESS_35_PERCENT))
                chance += talent->GetAmount();

        return roll_chance_i(chance);
    }

    void Register() override
    {
        DoCheckProc += AuraCheckProcFn(spell_tofu_earthliving_weapon::CheckProc);
    }
};

// -30675 - Lightning Overload, in place of spell_sha_lightning_overload: the same chance for Chain Lightning as for Lightning Bolt.
class spell_tofu_lightning_overload : public AuraScript
{
    PrepareAuraScript(spell_tofu_lightning_overload);

    bool Validate(SpellInfo const* /*spellInfo*/) override
    {
        return ValidateSpellInfo({ SPELL_LIGHTNING_OVERLOAD_LB, SPELL_LIGHTNING_OVERLOAD_CL });
    }

    bool CheckProc(ProcEventInfo& eventInfo)
    {
        SpellInfo const* spellInfo = eventInfo.GetSpellInfo();
        if (!spellInfo || !GetTarget()->IsPlayer() || !eventInfo.GetActionTarget() || !(spellInfo->SpellFamilyFlags[0] & 0x3))
            return false;

        // Chain Lightning procs on each target it hits; one chance per cast, on the target it was cast at.
        if (spellInfo->SpellFamilyFlags[0] & 0x2)
        {
            Spell const* spell = eventInfo.GetProcSpell();
            return spell && spell->m_targets.GetUnitTarget() == eventInfo.GetActionTarget();
        }

        return true;
    }

    void HandleProc(AuraEffect const* aurEff, ProcEventInfo& eventInfo)
    {
        PreventDefaultAction();

        SpellInfo const* spellInfo = eventInfo.GetSpellInfo();
        Unit* target = eventInfo.GetActionTarget();
        DamageInfo* damageInfo = eventInfo.GetDamageInfo();
        if (!spellInfo || !target || !damageInfo)
            return;

        // Half of the hit without its critical part; the second spell rolls its own.
        int32 damage = damageInfo->GetDamage() / 2;
        if (eventInfo.GetHitMask() & PROC_EX_CRITICAL_HIT)
            damage /= 2;

        GetTarget()->CastCustomSpell(spellInfo->SpellFamilyFlags[0] & 0x2 ? SPELL_LIGHTNING_OVERLOAD_CL : SPELL_LIGHTNING_OVERLOAD_LB, SPELLVALUE_BASE_POINT0, damage, target, true, nullptr, aurEff);
    }

    void Register() override
    {
        DoCheckProc += AuraCheckProcFn(spell_tofu_lightning_overload::CheckProc);
        OnEffectProc += AuraEffectProcFn(spell_tofu_lightning_overload::HandleProc, EFFECT_0, SPELL_AURA_DUMMY);
    }
};

// 60103 - Lava Lash, in place of spell_sha_lava_lash: 25% (35% with the glyph) once, and only for Flametongue on the off-hand weapon. The core adds 25% to every shaman weapon spell while either weapon has Flametongue.
class spell_tofu_lava_lash : public SpellScript
{
    PrepareSpellScript(spell_tofu_lava_lash);

    bool Load() override
    {
        return GetCaster()->IsPlayer();
    }

    void HandleDummy(SpellEffIndex /*effIndex*/)
    {
        Player* caster = GetCaster()->ToPlayer();
        AuraEffectList const& dummies = caster->GetAuraEffectsByType(SPELL_AURA_DUMMY);
        Item const* offHand = caster->GetItemByPos(INVENTORY_SLOT_BAG_0, EQUIPMENT_SLOT_OFFHAND);

        bool any = false;
        bool onOffHand = false;
        for (AuraEffect const* effect : dummies)
            if (effect->GetSpellInfo()->SpellFamilyName == SPELLFAMILY_SHAMAN && effect->GetSpellInfo()->SpellFamilyFlags[0] & 0x200000)
            {
                any = true;
                onOffHand |= offHand && effect->GetBase()->GetCastItemGUID() == offHand->GetGUID();
            }

        if (!any)
            return;

        float damage = GetHitDamage() / 1.25f;
        if (onOffHand)
            AddPct(damage, GetEffectValue());

        SetHitDamage(int32(damage));
    }

    using AuraEffectList = Unit::AuraEffectList;

    void Register() override
    {
        OnEffectHitTarget += SpellEffectFn(spell_tofu_lava_lash::HandleDummy, EFFECT_1, SPELL_EFFECT_DUMMY);
    }
};

// 52041 - Healing Stream Totem, in place of spell_sha_healing_stream_totem: Restorative Totems and the glyph count once, in the core's healing bonus of 52042.
class spell_tofu_healing_stream_totem : public SpellScript
{
    PrepareSpellScript(spell_tofu_healing_stream_totem);

    bool Validate(SpellInfo const* /*spellInfo*/) override
    {
        return ValidateSpellInfo({ SPELL_HEALING_STREAM_HEAL });
    }

    void HandleDummy(SpellEffIndex effIndex)
    {
        Unit* target = GetHitUnit();
        Unit* caster = GetCaster();
        if (!target || !caster)
            return;

        int32 heal = GetEffectValue();
        if (Unit* owner = caster->GetOwner())
            if (SpellInfo const* pulse = GetTriggeringSpell())
            {
                heal = int32(owner->SpellHealingBonusDone(target, pulse, heal, HEAL, effIndex));
                heal = int32(target->SpellHealingBonusTaken(owner, pulse, heal, HEAL));
            }

        caster->CastCustomSpell(target, SPELL_HEALING_STREAM_HEAL, &heal, nullptr, nullptr, true, nullptr, nullptr, GetOriginalCaster() ? GetOriginalCaster()->GetGUID() : ObjectGuid::Empty);
    }

    void Register() override
    {
        OnEffectHitTarget += SpellEffectFn(spell_tofu_healing_stream_totem::HandleDummy, EFFECT_0, SPELL_EFFECT_DUMMY);
    }
};

// -30482 - Molten Armor, in place of spell_mage_molten_armor: every melee hit, abilities included. Ranged and spell hits need Molten Shields.
class spell_tofu_molten_armor : public AuraScript
{
    PrepareAuraScript(spell_tofu_molten_armor);

    bool CheckProc(ProcEventInfo& eventInfo)
    {
        if (!eventInfo.GetSpellInfo() || eventInfo.GetTypeMask() & (PROC_FLAG_TAKEN_MELEE_AUTO_ATTACK | PROC_FLAG_TAKEN_SPELL_MELEE_DMG_CLASS))
            return true;

        Unit* target = eventInfo.GetActionTarget();
        AuraEffect const* talent = target ? target->GetAuraEffect(SPELL_AURA_ADD_FLAT_MODIFIER, SPELLFAMILY_MAGE, 16, EFFECT_0) : nullptr;
        return talent && roll_chance_i(talent->GetSpellInfo()->GetRank() * 50);
    }

    void Register() override
    {
        DoCheckProc += AuraCheckProcFn(spell_tofu_molten_armor::CheckProc);
    }
};

// -1454 - Life Tap, in place of spell_warl_life_tap: the health cost includes 150% of Spirit.
class spell_tofu_life_tap : public SpellScript
{
    PrepareSpellScript(spell_tofu_life_tap);

    bool Load() override
    {
        return GetCaster()->IsPlayer();
    }

    bool Validate(SpellInfo const* /*spellInfo*/) override
    {
        return ValidateSpellInfo({ SPELL_LIFE_TAP_ENERGIZE, SPELL_LIFE_TAP_ENERGIZE_PET });
    }

    int32 HealthCost(int32 base)
    {
        return base + int32(GetCaster()->GetStat(STAT_SPIRIT) * 1.5f);
    }

    // The core's downranking of the spell power part: 5% less per level from 2 levels above the rank's highest level.
    float DownrankFactor()
    {
        uint32 const maxLevel = GetSpellInfo()->MaxLevel;
        return maxLevel ? std::clamp((22.0f + float(maxLevel) - float(GetCaster()->GetLevel())) / 20.0f, 0.0f, 1.0f) : 1.0f;
    }

    void HandleDummy(SpellEffIndex /*effIndex*/)
    {
        Player* caster = GetCaster()->ToPlayer();
        Unit* target = GetHitUnit();
        if (!target)
            return;

        int32 const base = GetEffectValue();
        int32 mana = int32(std::round(base + caster->SpellBaseDamageBonusDone(SPELL_SCHOOL_MASK_SHADOW) * 0.5f * DownrankFactor()));

        target->ModifyHealth(-HealthCost(base));

        if (AuraEffect const* improved = caster->GetDummyAuraEffect(SPELLFAMILY_WARLOCK, WARLOCK_ICON_IMPROVED_LIFE_TAP, 0))
            AddPct(mana, improved->GetAmount());

        caster->CastCustomSpell(target, SPELL_LIFE_TAP_ENERGIZE, &mana, nullptr, nullptr, false);

        if (AuraEffect const* manaFeed = caster->GetAuraEffect(SPELL_AURA_ADD_FLAT_MODIFIER, SPELLFAMILY_WARLOCK, WARLOCK_ICON_MANA_FEED, 0))
        {
            int32 petMana = manaFeed->GetAmount();
            if (petMana > 0)
            {
                ApplyPct(petMana, mana);
                caster->CastCustomSpell(caster, SPELL_LIFE_TAP_ENERGIZE_PET, &petMana, nullptr, nullptr, true, nullptr);
            }
        }
    }

    SpellCastResult CheckCast()
    {
        return int32(GetCaster()->GetHealth()) > HealthCost(GetSpellInfo()->Effects[EFFECT_0].CalcValue(GetCaster())) ? SPELL_CAST_OK : SPELL_FAILED_FIZZLE;
    }

    void Register() override
    {
        OnEffectHitTarget += SpellEffectFn(spell_tofu_life_tap::HandleDummy, EFFECT_0, SPELL_EFFECT_DUMMY);
        OnCheckCast += SpellCheckCastFn(spell_tofu_life_tap::CheckCast);
    }
};

// -28176 - Fel Armor: spell power, so healing rises by the same amounts as spell damage.
class spell_tofu_fel_armor : public AuraScript
{
    PrepareAuraScript(spell_tofu_fel_armor);

    void Apply(AuraEffect const* aurEff, AuraEffectHandleModes /*mode*/)
    {
        Unit* target = GetTarget();
        int32 flat = aurEff->GetAmount();
        int32 spirit = GetEffect(EFFECT_0) ? GetEffect(EFFECT_0)->GetAmount() : 0;

        target->RemoveAurasDueToSpell(SPELL_FEL_ARMOR_HEALING);
        target->CastCustomSpell(target, SPELL_FEL_ARMOR_HEALING, &flat, &spirit, nullptr, true);
    }

    void Remove(AuraEffect const* /*aurEff*/, AuraEffectHandleModes /*mode*/)
    {
        GetTarget()->RemoveAurasDueToSpell(SPELL_FEL_ARMOR_HEALING);
    }

    void Register() override
    {
        AfterEffectApply += AuraEffectApplyFn(spell_tofu_fel_armor::Apply, EFFECT_2, SPELL_AURA_MOD_DAMAGE_DONE, AURA_EFFECT_HANDLE_REAL_OR_REAPPLY_MASK);
        AfterEffectRemove += AuraEffectRemoveFn(spell_tofu_fel_armor::Remove, EFFECT_2, SPELL_AURA_MOD_DAMAGE_DONE, AURA_EFFECT_HANDLE_REAL);
    }
};

void AddSC_tofu_spell_fixes()
{
    new TofuSpellData();
    new TofuSpellDamage();
    new TofuCatModel();

    RegisterSpellScript(spell_tofu_fanaticism);
    RegisterSpellScript(spell_tofu_righteous_fury);
    RegisterSpellScript(spell_tofu_blessed_life);
    RegisterSpellScript(spell_tofu_trap_cooldown);
    RegisterSpellScript(spell_tofu_focused_fire);
    RegisterSpellScript(spell_tofu_trueshot_aura);
    RegisterSpellScript(spell_tofu_glyph_of_trueshot_aura);
    RegisterSpellScript(spell_tofu_dismiss_pet);
    RegisterSpellScript(spell_tofu_thrill_of_the_hunt);
    RegisterSpellScript(spell_tofu_hunter_vs_wild);
    RegisterSpellScript(spell_tofu_envenom);
    RegisterSpellScript(spell_tofu_eviscerate);
    RegisterSpellScript(spell_tofu_flash_heal);
    RegisterSpellScript(spell_tofu_blessed_recovery);
    RegisterSpellScript(spell_tofu_army_of_the_dead);
    RegisterSpellScript(spell_tofu_lichflame);
    RegisterSpellScript(spell_tofu_windfury_weapon);
    RegisterSpellScript(spell_tofu_earthliving_weapon);
    RegisterSpellScript(spell_tofu_lightning_overload);
    RegisterSpellScript(spell_tofu_lava_lash);
    RegisterSpellScript(spell_tofu_healing_stream_totem);
    RegisterSpellScript(spell_tofu_molten_armor);
    RegisterSpellScript(spell_tofu_life_tap);
    RegisterSpellScript(spell_tofu_fel_armor);
}

void Addmod_tofu_spell_fixesScripts()
{
    AddSC_tofu_spell_fixes();
}
