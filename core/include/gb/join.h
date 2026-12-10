#pragma once
// A person changing outfit (World::joinOutfit). Shared with the npc-recruitment branch, which brings the other ways in
// (poverty, drives, faith, deeds); the vampire branch only needs "a person was turned by outfit X". Append causes at
// the end: they are saved as numbers.
#include "gb/types.h"

namespace gb {

enum class JoinCause : std::uint8_t {
    Turned,  // given the blood by the outfit's vampires (world_vampires.cpp): joins the coven, keeps his story, kin and grudges
};

}  // namespace gb
