# Procedural Combat Scars compatibility

Checked 2026-12-23 against the author's Grudgeborn test build 0.9.52 (nozarashi001, GPL-3.0; source branch
`release/0.9.25-grudgeborn`, which holds 0.9.52 with the API). `plugin/src/scars.cpp` talks to it through
`third_party/CombatScarsAPI/CombatScarsAPI.h` (MIT), which is identical in that build: API version 1, no rebuild needed for it.

What 0.9.45 and later do that concerns us (`Foes.cpp`, `FoeRules.h`):

| What | Effect on Grudgeborn |
|---|---|
| Wounds slow an enemy and weaken his blows, half at most | A temporary modifier. We read and write base values, so the two add up and nothing sticks. |
| An enemy under a quarter health with a serious open wound may yield or run, once, for three days | Never someone kept, unique, essential or protected. A nemesis is kept as soon as he is one (`scars::Tick`), so `mercy.cpp` decides how he ends. Ordinary men may yield. |
| A man who yielded stands about, alive | `people::GaveUp` recognises him; raids and checkpoints count him out, so they end without his death. He is not counted as killed. |
| Kept is kept until told otherwise, by form id | `scars::Forget` lets a body go when it is removed or no longer anyone's, so a stranger given the same id does not inherit the scars. |

Not seen in game yet: a nemesis below a quarter health fights on (its log never says "yields" or "runs" for him); a raid ends
once the last raider yields; "no longer kept" in both logs when a dead nemesis's body goes.
