// Dante Rebellion SDT swap, derived from Bono Yamato SDT swap (SE/AE, CommonLibSSE-NG, Address Library).
//
// While the Vergil SDT armour is worn (Sin Devil Trigger active) the Yamato weapon, scabbard and lace use a second
// set of meshes; when SDT ends they go back. Nothing in any ESP changes: the models of the existing forms are
// swapped in memory (so every patch / condition that points at the Yamato forms keeps working), then the weapon and
// scabbard are re-equipped so the new meshes load.
//
// Everything is driven by DanteRebellionSDTSwap.ini (see that file).

#include "RE/Skyrim.h"
#include "REL/Relocation.h"
#include "SKSE/SKSE.h"

#include <atomic>
#include <chrono>
#include <string>
#include <thread>
#include <vector>

#include "Support.h"

// <windows.h> turns GetObject into GetObjectA; the game headers declare the real name.
#undef GetObject

using namespace std::literals;

namespace
{
	constexpr const char* kIniPath = "Data\\SKSE\\Plugins\\DanteRebellionSDTSwap.ini";
	constexpr const char* kLogPath = "Data\\SKSE\\Plugins\\DanteRebellionSDTSwap.log";

	enum class Slot
	{
		kModel,     // weapon / static / any form with a plain model
		kArmaMale,  // armour addon, male third person
		kArmaFemale,
		kArmaMale1st,
		kArmaFemale1st
	};

	struct Entry
	{
		std::string  plugin;
		RE::FormID   local{ 0 };
		Slot         slot{ Slot::kModel };
		std::string  normal;  // model path while NOT in SDT
		std::string  sdt;     // model path while in SDT
		RE::TESForm* form{ nullptr };
	};

	struct Item
	{
		std::string plugin;
		RE::FormID  local{ 0 };
	};

	struct Config
	{
		bool         enabled{ true };
		int          delayMs{ 600 };
		std::string  sdtPlugin{ "OmecaOneDanteSDT.esp" };  // plugin of the SDT effect (used for log lines only)
		std::vector<Item> sdtArmors;  // any of these worn = SDT
		std::string  sdtEffPlugin;    // SDT-active magic effect on the player = SDT
		RE::FormID   sdtEffLocal{ 0 };
		bool         reequip{ true };
		int          pollMs{ 500 };
		int          gapMs{ 250 };
		int          weaponDelayMs{ 0 };  // early swap only: re-equip the scabbard at once, the weapon this many ms later (0 = together)
		bool         redraw{ true };
		bool         refresh{ true };   // Actor::Update3DModel after the re-equip
		bool         reset3d{ false };  // Actor::DoReset3D(false) after that (heavier, reloads every model)
		int          redrawMs{ 450 };
		std::vector<Entry> entries;
		std::vector<Item>  items;
		std::vector<Item>  startEffects;  // same idea, keyed on a magic effect being applied to the player
		std::vector<Item>  startSpells;  // casting any of these = SDT is starting: swap early, before the armour (and its fire VFX) arrive
	} g_cfg;

	std::atomic<unsigned> g_gen{ 0 };
	std::atomic<bool>     g_force{ false };  // SDT transform started but the armour is not on yet
	const auto            g_t0 = std::chrono::steady_clock::now();
	long long NowMs() { return std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - g_t0).count(); }
	int                   g_applied{ -1 };  // -1 unknown, 0 normal models, 1 SDT models (main thread only)
	bool                  g_dataLoaded{ false };

	std::vector<std::string> Split(const std::string& a_s, char a_sep)
	{
		std::vector<std::string> out;
		std::size_t              pos = 0;
		while (pos <= a_s.size()) {
			auto n = a_s.find(a_sep, pos);
			out.push_back(bono::Trim(std::string_view(a_s).substr(pos, n == std::string::npos ? std::string::npos : n - pos)));
			if (n == std::string::npos) break;
			pos = n + 1;
		}
		return out;
	}

	RE::FormID ParseId(const std::string& a_s)
	{
		return static_cast<RE::FormID>(std::strtoul(a_s.c_str(), nullptr, 0));
	}

	bool ParseSlot(const std::string& a_s, Slot& a_out)
	{
		auto s = bono::Lower(a_s);
		if (s == "model") a_out = Slot::kModel;
		else if (s == "arma_m") a_out = Slot::kArmaMale;
		else if (s == "arma_f") a_out = Slot::kArmaFemale;
		else if (s == "arma_m1") a_out = Slot::kArmaMale1st;
		else if (s == "arma_f1") a_out = Slot::kArmaFemale1st;
		else return false;
		return true;
	}

	void LoadConfig()
	{
		bono::Ini ini;
		bool      have = ini.Load(kIniPath);
		g_cfg.enabled = ini.GetBool("Enabled", true);
		g_cfg.delayMs = std::clamp(ini.GetInt("Delay", 600), 0, 5000);
		g_cfg.reequip = ini.GetBool("Reequip", true);
		g_cfg.pollMs  = std::clamp(ini.GetInt("PollMs", 500), 0, 10000);
		g_cfg.gapMs   = std::clamp(ini.GetInt("ReequipGap", 250), 0, 3000);
		g_cfg.redraw  = ini.GetBool("Redraw", true);
		g_cfg.weaponDelayMs = std::clamp(ini.GetInt("WeaponDelay", 0), 0, 8000);
		g_cfg.redrawMs = std::clamp(ini.GetInt("RedrawGap", 450), 100, 3000);
		g_cfg.refresh = ini.GetBool("Refresh", true);
		g_cfg.reset3d = ini.GetBool("Reset3D", false);
		bono::Log::Get().Init(kLogPath, ini.GetBool("LogEnabled", false), ini.GetInt("MaxLogLines", 2000));

		for (auto& line : ini.GetAll("SDTArmor")) {
			auto p = Split(line, '|');
			if (p.size() != 2) { bono::Logf("bad SDTArmor line: {}", line); continue; }
			g_cfg.sdtArmors.push_back({ p[0], ParseId(p[1]) });
		}
		{
			auto e = Split(ini.GetString("SDTEffect", ""), '|');
			if (e.size() == 2) {
				g_cfg.sdtEffPlugin = e[0];
				g_cfg.sdtEffLocal  = ParseId(e[1]);
				g_cfg.sdtPlugin    = e[0];
			}
		}
		bono::Logf("SDT detection: {} armours, effect {}", g_cfg.sdtArmors.size(), g_cfg.sdtEffPlugin);

		// Swap=plugin|formid|slot|normal model|SDT model
		for (auto& line : ini.GetAll("Swap")) {
			auto p = Split(line, '|');
			Entry e;
			if (p.size() != 5 || !ParseSlot(p[2], e.slot)) {
				bono::Logf("bad Swap line: {}", line);
				continue;
			}
			e.plugin = p[0];
			e.local  = ParseId(p[1]);
			e.normal = p[3];
			e.sdt    = p[4];
			g_cfg.entries.push_back(std::move(e));
		}

		// Reequip=plugin|formid  (weapon / scabbard that must reload its mesh)
		for (auto& line : ini.GetAll("Item")) {
			auto p = Split(line, '|');
			if (p.size() != 2) {
				bono::Logf("bad Item line: {}", line);
				continue;
			}
			g_cfg.items.push_back({ p[0], ParseId(p[1]) });
		}
		for (auto& line : ini.GetAll("StartSpell")) {
			auto p = Split(line, '|');
			if (p.size() != 2) {
				bono::Logf("bad StartSpell line: {}", line);
				continue;
			}
			g_cfg.startSpells.push_back({ p[0], ParseId(p[1]) });
		}
		for (auto& line : ini.GetAll("StartEffect")) {
			auto p = Split(line, '|');
			if (p.size() != 2) {
				bono::Logf("bad StartEffect line: {}", line);
				continue;
			}
			g_cfg.startEffects.push_back({ p[0], ParseId(p[1]) });
		}
		bono::Logf("start triggers: {} spells, {} effects", g_cfg.startSpells.size(), g_cfg.startEffects.size());
		bono::Logf("config loaded ({}): {} swaps, {} items, delay {} ms", have ? "ini" : "no ini", g_cfg.entries.size(), g_cfg.items.size(), g_cfg.delayMs);
	}

	// ------------------------------------------------------------------ model swap
	RE::TESModel* GetModelSlot(Entry& a_e)
	{
		if (!a_e.form) return nullptr;
		if (a_e.slot == Slot::kModel) return skyrim_cast<RE::TESModel*>(a_e.form);
		auto* arma = a_e.form->As<RE::TESObjectARMA>();
		if (!arma) return nullptr;
		switch (a_e.slot) {
		case Slot::kArmaMale: return &arma->bipedModels[RE::SEXES::kMale];
		case Slot::kArmaFemale: return &arma->bipedModels[RE::SEXES::kFemale];
		case Slot::kArmaMale1st: return &arma->bipedModel1stPersons[RE::SEXES::kMale];
		case Slot::kArmaFemale1st: return &arma->bipedModel1stPersons[RE::SEXES::kFemale];
		default: return nullptr;
		}
	}

	bool SamePath(const char* a_a, const std::string& a_b)
	{
		return a_a && bono::Lower(a_a) == bono::Lower(a_b);
	}

	// Returns true when at least one model path actually changed.
	bool ApplyModels(bool a_sdt)
	{
		auto* dh = RE::TESDataHandler::GetSingleton();
		if (!dh) return false;
		bool changed = false;
		for (auto& e : g_cfg.entries) {
			if (!e.form) {
				e.form = dh->LookupForm(e.local, e.plugin);
				if (!e.form) {
					bono::Logf("form not found: {} {:X}", e.plugin, e.local);
					continue;
				}
			}
			auto* m = GetModelSlot(e);
			if (!m) {
				bono::Logf("no model slot on {} {:X}", e.plugin, e.local);
				continue;
			}
			const auto& want = a_sdt ? e.sdt : e.normal;
			if (SamePath(m->GetModel(), want)) continue;
			bono::Logf("{} {:X}: '{}' -> '{}'", e.plugin, e.local, m->GetModel() ? m->GetModel() : "", want);
			m->SetModel(want.c_str());
			changed = true;
		}
		return changed;
	}

	struct Pending
	{
		RE::FormID id;
		bool       weapon;
		bool       right;
	};

	// Phase 2 (a later frame): put the items back on so the game builds their 3D from the new models.
	void EquipPending(std::vector<Pending> a_list, bool a_wasDrawn)
	{
		auto* pc = RE::PlayerCharacter::GetSingleton();
		auto* em = RE::ActorEquipManager::GetSingleton();
		auto* dom = RE::BGSDefaultObjectManager::GetSingleton();
		if (!pc || !em || !dom) return;
		auto* rightHand = dom->GetObject<RE::BGSEquipSlot>(RE::DEFAULT_OBJECT::kRightHandEquip);
		for (auto& p : a_list) {
			auto* obj = RE::TESForm::LookupByID<RE::TESBoundObject>(p.id);
			if (!obj) continue;
			const RE::BGSEquipSlot* slot = (p.weapon && p.right) ? rightHand : nullptr;
			bono::Logf("equip again {:X}", p.id);
			em->EquipObject(pc, obj, nullptr, 1, slot, false, true, false, true);
		}
		// The sword's glow/FX are started by the draw event; a freshly built sword misses it, so sheathe and draw again.
		if (a_wasDrawn && g_cfg.redraw) {
			const int gap = g_cfg.redrawMs;
			std::thread([gap] {
				std::this_thread::sleep_for(std::chrono::milliseconds(gap));
				if (auto* t = SKSE::GetTaskInterface()) t->AddTask([] {
					if (auto* p = RE::PlayerCharacter::GetSingleton()) {
						bono::Logf("redraw: sheathe");
						p->DrawWeaponMagicHands(false);
					}
				});
				std::this_thread::sleep_for(std::chrono::milliseconds(gap));
				if (auto* t = SKSE::GetTaskInterface()) t->AddTask([] {
					if (auto* p = RE::PlayerCharacter::GetSingleton()) {
						bono::Logf("redraw: draw");
						p->DrawWeaponMagicHands(true);
					}
				});
			}).detach();
		}
	}

	// Phase 1: take the changed items off now; phase 2 puts them back ReequipGap ms later (not in the same frame,
	// otherwise the engine keeps the old 3D).
	// a_mode: 0 = all items, 1 = everything except weapons, 2 = weapons only
	void ReequipItems(RE::PlayerCharacter* a_pc, int a_mode = 0)
	{
		auto* em = RE::ActorEquipManager::GetSingleton();
		auto* dom = RE::BGSDefaultObjectManager::GetSingleton();
		auto* dh = RE::TESDataHandler::GetSingleton();
		if (!em || !dom || !dh) return;
		auto* rightHand = dom->GetObject<RE::BGSEquipSlot>(RE::DEFAULT_OBJECT::kRightHandEquip);

		const bool wasDrawn = a_pc->AsActorState() && a_pc->AsActorState()->IsWeaponDrawn();
		std::vector<Pending> pending;
		for (auto& it : g_cfg.items) {
			auto* form = dh->LookupForm(it.local, it.plugin);
			auto* obj  = form ? form->As<RE::TESBoundObject>() : nullptr;
			if (!obj) {
				bono::Logf("item not found: {} {:X}", it.plugin, it.local);
				continue;
			}
			if (a_mode == 1 && obj->Is(RE::FormType::Weapon)) continue;
			if (a_mode == 2 && !obj->Is(RE::FormType::Weapon)) continue;
			if (obj->Is(RE::FormType::Weapon)) {
				const bool right = a_pc->GetEquippedObject(false) == form;
				const bool left  = a_pc->GetEquippedObject(true) == form;
				if (!right && !left) continue;
				const RE::BGSEquipSlot* slot = right ? rightHand : nullptr;
				bono::Logf("unequip weapon {:X} ({})", it.local, right ? "right" : "left");
				em->UnequipObject(a_pc, obj, nullptr, 1, slot, false, true, false, true);
				pending.push_back({ obj->GetFormID(), true, right });
			} else if (obj->Is(RE::FormType::Armor)) {
				if (!a_pc->GetWornArmor(obj->GetFormID())) continue;
				bono::Logf("unequip armour {:X}", it.local);
				em->UnequipObject(a_pc, obj, nullptr, 1, nullptr, false, true, false, true);
				pending.push_back({ obj->GetFormID(), false, false });
			}
		}
		if (pending.empty()) return;
		const int gap = g_cfg.gapMs;
		std::thread([pending, gap, wasDrawn] {
			std::this_thread::sleep_for(std::chrono::milliseconds(gap));
			if (auto* t = SKSE::GetTaskInterface()) t->AddTask([pending, wasDrawn] { EquipPending(pending, wasDrawn); });
		}).detach();
	}

	bool IsSDTWorn(RE::PlayerCharacter* a_pc)
	{
		auto* dh = RE::TESDataHandler::GetSingleton();
		if (!dh) return false;
		for (auto& a : g_cfg.sdtArmors) {
			auto id = dh->LookupFormID(a.local, a.plugin);
			if (id != 0 && a_pc->GetWornArmor(id) != nullptr) return true;
		}
		if (!g_cfg.sdtEffPlugin.empty()) {
			auto id = dh->LookupFormID(g_cfg.sdtEffLocal, g_cfg.sdtEffPlugin);
			if (id != 0) {
				auto* mgef = RE::TESForm::LookupByID<RE::EffectSetting>(id);
				auto* mt   = a_pc->AsMagicTarget();
				if (mgef && mt && mt->HasMagicEffect(mgef)) return true;
			}
		}
		return false;
	}

	bool SDTState(RE::PlayerCharacter* a_pc) { return g_force.load() || IsSDTWorn(a_pc); }

	// main thread
	// Diagnostic: what is the weapon record's model now, and which nodes hang under the player's weapon bones.
	void DumpNode(RE::NiAVObject* a_o, int a_depth, const std::string& a_indent)
	{
		if (!a_o || a_depth > 5) return;
		bono::Logf("{}{} [{}]{}", a_indent, a_o->name.c_str(), a_o->GetRTTI() ? a_o->GetRTTI()->GetName() : "?", a_o->GetFlags().any(RE::NiAVObject::Flag::kHidden) ? " HIDDEN" : "");
		if (auto* n = a_o->AsNode()) {
			for (auto& c : n->GetChildren()) DumpNode(c.get(), a_depth + 1, a_indent + "  ");
		}
	}

	void DiagWeapon()
	{
		auto* pc = RE::PlayerCharacter::GetSingleton();
		if (!pc) return;
		for (auto& e : g_cfg.entries) {
			auto* m = GetModelSlot(e);
			bono::Logf("diag: record {} {:X} model now '{}'", e.plugin, e.local, (m && m->GetModel()) ? m->GetModel() : "?");
		}
		auto* root = pc->Get3D(false);
		if (!root) { bono::Logf("diag: no 3D"); return; }
		for (const char* nm : { "WEAPON", "SHIELD", "WeaponSword", "WeaponBack", "WeaponAxe", "WeaponMace", "WeaponDagger", "WeaponBow", "QUIVER" }) {
			if (auto* o = root->GetObjectByName(nm)) {
				bono::Logf("diag: bone {} children:", nm);
				DumpNode(o, 0, "  ");
			}
		}
		bono::Logf("diag: drawn={}", pc->AsActorState()->IsWeaponDrawn());
	}

	void Evaluate()
	{
		auto* pc = RE::PlayerCharacter::GetSingleton();
		if (!pc || !pc->Is3DLoaded() || !g_dataLoaded) return;
		const int sdt = SDTState(pc) ? 1 : 0;
		if (auto* dh = RE::TESDataHandler::GetSingleton()) {
			auto eid = g_cfg.sdtEffPlugin.empty() ? 0u : dh->LookupFormID(g_cfg.sdtEffLocal, g_cfg.sdtEffPlugin);
			auto* mg = eid ? RE::TESForm::LookupByID<RE::EffectSetting>(eid) : nullptr;
			bono::Logf("probe: effect id {:X} found={} onPlayer={}", eid, mg != nullptr, (mg && pc->AsMagicTarget()) ? pc->AsMagicTarget()->HasMagicEffect(mg) : false);
			for (auto& ar : g_cfg.sdtArmors) {
				auto aid = dh->LookupFormID(ar.local, ar.plugin);
				bono::Logf("probe: armour {} {:X} -> id {:X} worn={}", ar.plugin, ar.local, aid, aid != 0 && pc->GetWornArmor(aid) != nullptr);
			}
		}
		const bool changed = ApplyModels(sdt != 0);
		bono::Logf("evaluate: SDT={} applied={} changed={}", sdt, g_applied, changed);
		g_applied = sdt;
		if (changed && g_cfg.reequip) {
			if (sdt == 1 && g_force.load() && g_cfg.weaponDelayMs > 0) {
				// early swap: scabbard now, weapon after WeaponDelay (taking the weapon off mid-transform freezes the player)
				ReequipItems(pc, 1);
				const int d = g_cfg.weaponDelayMs;
				bono::Logf("weapon re-equip postponed by {} ms", d);
				std::thread([d] {
					std::this_thread::sleep_for(std::chrono::milliseconds(d));
					if (auto* t = SKSE::GetTaskInterface()) t->AddTask([] {
						if (auto* p = RE::PlayerCharacter::GetSingleton()) {
							bono::Logf("[{} ms] weapon re-equip now", NowMs());
							ReequipItems(p, 2);
						}
					});
				}).detach();
			} else {
				ReequipItems(pc, 0);
			}
		}
		if (changed && (g_cfg.refresh || g_cfg.reset3d)) {
			const int wait = g_cfg.gapMs + 500;
			std::thread([wait] {
				std::this_thread::sleep_for(std::chrono::milliseconds(wait));
				if (auto* t = SKSE::GetTaskInterface()) t->AddTask([] {
					if (auto* p = RE::PlayerCharacter::GetSingleton(); p && p->Is3DLoaded()) {
						if (g_cfg.refresh) { bono::Logf("refresh: Update3DModel"); p->Update3DModel(); }
					}
				});
				if (g_cfg.reset3d) {
					std::this_thread::sleep_for(std::chrono::milliseconds(700));
					if (auto* t = SKSE::GetTaskInterface()) t->AddTask([] {
						if (auto* p = RE::PlayerCharacter::GetSingleton(); p && p->Is3DLoaded()) { bono::Logf("refresh: DoReset3D"); p->DoReset3D(false); }
					});
				}
			}).detach();
		}
		std::thread([] {
			for (int ms : { 1500, 5000 }) {
				std::this_thread::sleep_for(std::chrono::milliseconds(ms == 1500 ? 2800 : 3500));
				if (auto* t = SKSE::GetTaskInterface()) t->AddTask([ms] { bono::Logf("diag after {} ms:", ms == 1500 ? 2800 : 6300); DiagWeapon(); });
			}
		}).detach();
	}

	void Schedule(int a_delayMs)
	{
		const auto gen = ++g_gen;
		std::thread([gen, a_delayMs] {
			std::this_thread::sleep_for(std::chrono::milliseconds(a_delayMs));
			if (auto* t = SKSE::GetTaskInterface()) {
				t->AddTask([gen] {
					if (gen != g_gen.load()) return;  // a newer equip event will handle it
					Evaluate();
				});
			}
		}).detach();
	}


	// Safety net: some ways of leaving SDT never send an equip/unequip event for the armour.
	// Every PollMs, if the worn state differs from what is applied for two checks in a row, re-evaluate.
	void StartPoll()
	{
		if (g_cfg.pollMs <= 0) return;
		std::thread([] {
			int mismatches = 0;
			for (;;) {
				std::this_thread::sleep_for(std::chrono::milliseconds(g_cfg.pollMs));
				if (auto* t = SKSE::GetTaskInterface()) {
					t->AddTask([&mismatches] {
						auto* pc = RE::PlayerCharacter::GetSingleton();
						if (!pc || !pc->Is3DLoaded() || !g_dataLoaded || g_applied < 0) { mismatches = 0; return; }
						const int sdt = SDTState(pc) ? 1 : 0;
						if (sdt == g_applied) { mismatches = 0; return; }
						if (++mismatches >= 2) {
							mismatches = 0;
							bono::Logf("poll: state changed to SDT={} without an event", sdt);
							Evaluate();
						}
					});
				}
			}
		}).detach();
	}

	// ------------------------------------------------------------------ events
	class EquipSink : public RE::BSTEventSink<RE::TESEquipEvent>
	{
	public:
		static EquipSink* Get()
		{
			static EquipSink s;
			return &s;
		}

		RE::BSEventNotifyControl ProcessEvent(const RE::TESEquipEvent* a_event, RE::BSTEventSource<RE::TESEquipEvent>*) override
		{
			if (!g_cfg.enabled || !a_event || !a_event->actor || !a_event->actor->IsPlayerRef()) return RE::BSEventNotifyControl::kContinue;
			auto* dh = RE::TESDataHandler::GetSingleton();
			if (!dh) return RE::BSEventNotifyControl::kContinue;
			bool isSdtArmor = false;
			for (auto& a : g_cfg.sdtArmors) {
				if (a_event->baseObject == dh->LookupFormID(a.local, a.plugin)) { isSdtArmor = true; break; }
			}
			if (isSdtArmor) {
				bono::Logf("[{} ms] SDT armour {} event", NowMs(), a_event->equipped ? "equip" : "unequip");
				g_force = false;  // from here on the worn armour decides
				Schedule(g_cfg.delayMs);
			}
			return RE::BSEventNotifyControl::kContinue;
		}
	};

	// SDT is starting: switch the look now (before the armour and its fire effect arrive).
	void TriggerEarly(const char* a_what, RE::FormID a_local)
	{
		if (g_force.exchange(true)) return;  // already triggered for this transform
		bono::Logf("[{} ms] SDT start ({} {:X}): swapping early", NowMs(), a_what, a_local);
		Schedule(50);
		// safety: if the armour never comes, give up and go back
		std::thread([] {
			std::this_thread::sleep_for(std::chrono::milliseconds(6000));
			if (auto* t = SKSE::GetTaskInterface()) t->AddTask([] {
				auto* pc = RE::PlayerCharacter::GetSingleton();
				if (g_force.load() && pc && !IsSDTWorn(pc)) {
					bono::Logf("SDT armour never arrived, undoing early swap");
					g_force = false;
					Evaluate();
				}
			});
		}).detach();
	}

	std::string PluginOf(RE::FormID a_id)
	{
		auto* f = RE::TESForm::LookupByID(a_id);
		auto* file = f ? f->GetFile(0) : nullptr;
		return file ? std::string(file->GetFilename()) : std::string("?");
	}

	bool FromSDTPlugin(RE::FormID a_id)
	{
		auto* f = RE::TESForm::LookupByID(a_id);
		auto* file = f ? f->GetFile(0) : nullptr;
		return file && _stricmp(std::string(file->GetFilename()).c_str(), g_cfg.sdtPlugin.c_str()) == 0;
	}

	class SpellSink : public RE::BSTEventSink<RE::TESSpellCastEvent>
	{
	public:
		static SpellSink* Get()
		{
			static SpellSink s;
			return &s;
		}

		RE::BSEventNotifyControl ProcessEvent(const RE::TESSpellCastEvent* a_event, RE::BSTEventSource<RE::TESSpellCastEvent>*) override
		{
			if (!g_cfg.enabled || !a_event || !a_event->object || !a_event->object->IsPlayerRef()) return RE::BSEventNotifyControl::kContinue;
			auto* dh = RE::TESDataHandler::GetSingleton();
			if (!dh) return RE::BSEventNotifyControl::kContinue;
			if (a_event->object && a_event->object->IsPlayerRef()) bono::Logf("[{} ms] player cast: {} {:X}", NowMs(), PluginOf(a_event->spell), a_event->spell);
			for (auto& sp : g_cfg.startSpells) {
				if (a_event->spell == dh->LookupFormID(sp.local, sp.plugin)) {
					TriggerEarly("spell", sp.local);
					break;
				}
			}
			return RE::BSEventNotifyControl::kContinue;
		}
	};

	class EffectSink : public RE::BSTEventSink<RE::TESMagicEffectApplyEvent>
	{
	public:
		static EffectSink* Get()
		{
			static EffectSink s;
			return &s;
		}

		RE::BSEventNotifyControl ProcessEvent(const RE::TESMagicEffectApplyEvent* a_event, RE::BSTEventSource<RE::TESMagicEffectApplyEvent>*) override
		{
			if (!g_cfg.enabled || !a_event || !a_event->target || !a_event->target->IsPlayerRef()) return RE::BSEventNotifyControl::kContinue;
			auto* dh = RE::TESDataHandler::GetSingleton();
			if (!dh) return RE::BSEventNotifyControl::kContinue;
			
			if (!g_cfg.sdtEffPlugin.empty() && a_event->magicEffect == dh->LookupFormID(g_cfg.sdtEffLocal, g_cfg.sdtEffPlugin)) {
				bono::Logf("[{} ms] SDT effect applied", NowMs());
				Schedule(g_cfg.delayMs);
			}
			for (auto& ef : g_cfg.startEffects) {
				if (a_event->magicEffect == dh->LookupFormID(ef.local, ef.plugin)) {
					TriggerEarly("effect", ef.local);
					break;
				}
			}
			return RE::BSEventNotifyControl::kContinue;
		}
	};

	void OnSKSEMessage(SKSE::MessagingInterface::Message* a_msg)
	{
		switch (a_msg->type) {
		case SKSE::MessagingInterface::kDataLoaded:
			g_dataLoaded = true;
			if (g_cfg.enabled) StartPoll();
			if (g_cfg.enabled) {
				RE::ScriptEventSourceHolder::GetSingleton()->AddEventSink(EquipSink::Get());
				RE::ScriptEventSourceHolder::GetSingleton()->AddEventSink(SpellSink::Get());
				RE::ScriptEventSourceHolder::GetSingleton()->AddEventSink(EffectSink::Get());
			}
			break;
		case SKSE::MessagingInterface::kPostLoadGame:
		case SKSE::MessagingInterface::kNewGame:
			// the save may be in SDT or not, whatever the previous save left in memory
			g_applied = -1;
			g_force = false;
			if (g_cfg.enabled) Schedule(std::max(g_cfg.delayMs, 1500));
			break;
		default:
			break;
		}
	}
}

SKSEPluginLoad(const SKSE::LoadInterface* a_skse)
{
	SKSE::Init(a_skse);
	LoadConfig();
	bono::Logf("runtime {}", REL::Module::get().version().string());
	if (auto* msg = SKSE::GetMessagingInterface()) msg->RegisterListener(OnSKSEMessage);
	return true;
}
