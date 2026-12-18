// Combat Scars - API for other SKSE plugins
//
// MIT License. This file only: the mod itself is GPL-3.0-or-later.
//
// Copyright (c) 2026 nozarashi001
//
// Permission is hereby granted, free of charge, to any person obtaining a copy of this software and associated documentation files
// (the "Software"), to deal in the Software without restriction, including without limitation the rights to use, copy, modify, merge,
// publish, distribute, sublicense, and/or sell copies of the Software, and to permit persons to whom the Software is furnished to do
// so, subject to the following conditions:
//
// The above copyright notice and this permission notice shall be included in all copies or substantial portions of the Software.
//
// THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND, EXPRESS OR IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF
// MERCHANTABILITY, FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT. IN NO EVENT SHALL THE AUTHORS OR COPYRIGHT HOLDERS BE LIABLE
// FOR ANY CLAIM, DAMAGES OR OTHER LIABILITY, WHETHER IN AN ACTION OF CONTRACT, TORT OR OTHERWISE, ARISING FROM, OUT OF OR IN
// CONNECTION WITH THE SOFTWARE OR THE USE OR OTHER DEALINGS IN THE SOFTWARE.
//
// ---------------------------------------------------------------------------------------------------------------------------------
// How to use it (Combat Scars 0.9.24 or later):
//
//   #include "CombatScarsAPI.h"
//
//   // once the game's data is loaded (SKSE kDataLoaded, or later)
//   auto* scars = CombatScarsAPI::Request();   // nullptr: Combat Scars is not installed, or too old
//   if (scars) {
//       scars->Keep(nemesis, true);                                                              // his scars stay with him
//       scars->AddWound(nemesis, CombatScarsAPI::Kind::kCut, CombatScarsAPI::Place::kEye, 2.0f, true);  // an old scar across the eye
//       scars->AddListener(OnMark);                                                               // told of every new mark
//   }
//
// Call everything from the game's main thread (an SKSE task, a Papyrus native, an event sink). A call from another thread is not lost:
// Keep and AddWound are queued to the main thread, CountMarks returns 0. Listeners are called on the main thread.
// The player's settings still apply: if they turned scars off for people or beasts, AddWound returns false and nothing is made.
// ---------------------------------------------------------------------------------------------------------------------------------
#pragma once

#include <cstdint>
#ifndef _WINDOWS_  // already there in most SKSE plugins (spdlog brings it)
#	ifndef NOMINMAX
#		define NOMINMAX
#	endif
#	include <Windows.h>
#endif

namespace RE
{
	class Actor;
}

namespace CombatScarsAPI
{
	enum class InterfaceVersion : std::uint8_t
	{
		kV1 = 1,
		kLatest = kV1
	};

	// what made the wound
	enum class Kind : std::uint32_t
	{
		kCut,     // a blade
		kChop,    // an axe
		kStab,    // a point, a horn
		kBlunt,   // a mace, a hammer, a fist, a hoof: a bruise, a swelling, a split
		kClaw,
		kBite,
		kArrow,
		kBurn,    // fire, lava, sun, steam
		kFrost,
		kShock,
		kPoison,
		kAcid,
		kMagic    // any other spell (blood, shadow, necrotic, arcane...): only reported by listeners, AddWound makes it arcane
	};

	// where on the body
	enum class Place : std::uint32_t
	{
		kAny,     // where such a blow lands
		kFace,    // one of the face's own wounds that fits the kind (a split brow, a broken nose, a cut lip...)
		kEye,     // across the eye (blade, axe), a black eye (blunt), claws over the eye; else the face
		kHead,    // anywhere on the head
		kArm,
		kHand,
		kTorso,
		kBack,
		kLeg,
		kFoot
	};

	// a new mark on someone (listeners)
	struct MarkEvent
	{
		std::uint32_t actor = 0;      // the actor's form ID (0x14: the player)
		std::uint32_t mark = 0;       // the mark's own number, unique in the save
		Kind          kind = Kind::kCut;
		bool          onHead = false; // on the head or the face
		bool          fromAPI = false;  // made by AddWound (any plugin's), not by a blow or a spell in the world
	};
	using MarkListener = void (*)(const MarkEvent& a_event);

	class IVCombatScars1
	{
	public:
		// Combat Scars' own version: major << 16 | minor << 8 | patch (0.9.24: 0x000918)
		virtual std::uint32_t GetVersion() const = 0;

		// a_keep true: that actor's scars are kept, saved and shown again whenever he is loaded, even an actor made in game (0xFF...),
		// dead or not, beyond the 48 people followed and with as many marks as a follower (48). False: back to the usual rules.
		// Kept in the save. The player is always kept.
		virtual bool Keep(RE::Actor* a_actor, bool a_keep) = 0;
		virtual bool IsKept(RE::Actor* a_actor) const = 0;

		// a wound without a blow: a fight off-screen. a_age: 0 fresh, 1 scab, 2 pink, 3 healed (fractions between). a_permanent: it never
		// fades. Made at once if the actor is loaded, else when he next is (kept in the save meanwhile). True: made, or waiting. False: no
		// actor, scars off for his kind in the player's settings, or no bare skin there right now (armour, helmet): try another place
		virtual bool AddWound(RE::Actor* a_actor, Kind a_kind, Place a_place, float a_age, bool a_permanent) = 0;

		// how many marks he has now, and how many of them on the head (o_onHead may be null)
		virtual std::uint32_t CountMarks(RE::Actor* a_actor, std::uint32_t* o_onHead) const = 0;

		// told of every new mark, on anyone (one listener is added once; remove it before your plugin is unloaded, if ever)
		virtual void AddListener(MarkListener a_listener) = 0;
		virtual void RemoveListener(MarkListener a_listener) = 0;

	protected:
		~IVCombatScars1() = default;
	};

	// Combat Scars' API, or nullptr. Its DLL exports: void* RequestPluginAPI(InterfaceVersion)
	inline IVCombatScars1* Request(InterfaceVersion a_version = InterfaceVersion::kLatest)
	{
		using Get = void* (*)(InterfaceVersion);
		const HMODULE dll = ::GetModuleHandleW(L"ProceduralCombatScars.dll");
		if (!dll)
			return nullptr;
		auto* get = reinterpret_cast<Get>(::GetProcAddress(dll, "RequestPluginAPI"));
		return get ? static_cast<IVCombatScars1*>(get(a_version)) : nullptr;
	}
}
