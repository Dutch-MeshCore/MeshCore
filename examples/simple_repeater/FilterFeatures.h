#pragma once

// Filter rules that small-flash boards leave out.
//
// DMC_FILTER_LITE (set for every STM32 build in platformio.ini) switches on the
// DMC_NO_FILTER_* list below. Each one can also be set on its own. A rule that
// is compiled out:
//   - is not listed in `filter help` or its groups (the Toolbox reads those
//     lists to see what a board can do);
//   - answers its command and its stats topic with FILTER_ABSENT_REPLY, not
//     with "command error";
//   - keeps its bytes in /filter_prefs, so a file moves between builds intact.
//
// A new rule that is too big for 256 KB flash adds a DMC_NO_FILTER_<NAME> here,
// guards its code, help word and stats topic with it, and names its command in
// FILTER_ABSENT_COMMANDS in Filter.cpp.

#ifdef DMC_FILTER_LITE
  #define DMC_NO_FILTER_FLOW          // filter flow, filter stats flow
  #define DMC_NO_FILTER_WHITELIST     // filter whitelist, filter stats whitelist
  #define DMC_NO_FILTER_ADVERT_TIME   // filter advert time, the advert time line of filter stats advert
  #define DMC_NO_FILTER_UNSCOPED      // filter hops unscoped, filter stats unscoped
  #define DMC_NO_FILTER_MULTIPART     // filter multipart, filter stats multipart
  #define DMC_NO_FILTER_WATCH         // filter watch: the sender/text rules read Public only
  #define DMC_NO_FILTER_ALLOW         // filter allow, filter stats allow
  #define DMC_NO_FILTER_PATH_FIRST    // filter path first (the path list itself stays)
  #define DMC_NO_FILTER_KEY           // filter key, filter stats key
  #define DMC_NO_FILTER_FORGED        // filter forged, filter stats forged
  #define DMC_NO_FILTER_AIR           // filter air, filter stats air gate (~0.9 KB of RAM too)
  #define DMC_NO_FILTER_BIG_RULES     // 8 short sender and text rules, no pages, no `filter rules` (~9 KB of RAM)
#endif
// Not in the list above, but can be set on its own:
//   DMC_NO_FILTER_AGE                // filter age, filter stats age (~0.5 KB)

// The reply of a command or stats topic this build left out.
#define FILTER_ABSENT_REPLY "> Filter: %s not supported on this board"
