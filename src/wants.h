#pragma once
// What there is to download, by EA's content indexes, and which part of it a choice wants.
//
// dlc/DLCIndex.zip holds one XML file listing the per-version indexes:
//   <IndexFile index="dlc:DLCIndex-v4_69_UNTROUBLEDVASES_PATCH2-r497432-LYOXW1QI.zip" />
// each of those is a zip of one XML file with a <Package> per content file:
//   <Package platform="all" tier="ipad3" minVersion="4.69.0" ...>
//     <FileName val="4_69_UntroubledVases_Patch2_O0XTYOZLM6ZN:gamescripts-r497432-LYOXW1QI.zip" />
//     <Language val="en" /> <FileSize val="1234" />  (KB)
//   </Package>
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define LANG_COUNT 17
extern const char *const g_lang_codes[LANG_COUNT];   // "en", "fr", ...
extern const char *const g_lang_names[LANG_COUNT];   // "English", "French", ...

typedef enum {
    LITE,                       // what the game itself uses on the Vita
    AS_SCRIPT,                  // the languages and sizes that the script lists (script.h), every version
    FULL                        // every version, size and platform, in the chosen languages
} Mode;

typedef struct {
    Mode mode;
    char script_languages[200], script_tiers[200];     // AS_SCRIPT: ",all,en,"; "": every one
    bool all_languages;
    bool lang[LANG_COUNT];      // languages wanted (language-free packages always come)
    char extra_tiers[96];       // lite: more sizes, learned from what the game asked for ("50,retina")
} Choice;

typedef struct {
    char rel[176];              // "GROUP/FILE.zip", the path under .../simpsons/
    uint32_t kb;                // the size EA's index gives
} Package;

typedef struct {
    Package *p;
    int n, cap;
    uint32_t *slots;            // hash set over rel (index + 1; 0 empty) so a file is listed once
    int nslots;
} PackageList;

void packages_free(PackageList *l);
void packages_add(PackageList *l, const char *rel, uint32_t kb);   // once per rel

// The per-version index files the master index names ("dlc/DLCIndex-....zip"). Returns how many.
int index_list_indexes(const char *master_xml, char (*out)[176], int max);
// Lite takes only the 4.69 indexes (the game is 4.69.5), the others all of them.
bool index_wanted(const char *rel, const Choice *c);
// Adds the packages of one index that the choice wants. Returns how many the index has in all.
int index_add_packages(const char *xml, size_t len, const Choice *c, PackageList *l);

// Lite's rule: platform all or android, made for 4.69.5 or older, and one of the sizes the game uses on the Vita's
// screen: "iphone" menus, "25" pictures, wav sounds, and files for every size; plus extra (a comma list, may be NULL).
bool index_lite_wants(const char *platform, const char *tier, const char *min_version, const char *extra);
// The size in a package's file name ("BGDLCMenu-iphone-r65332-590BB3C1.zip" -> "iphone"), if it names one
// of EA's sizes (25, 50, 100, retina, iphone, ipad, ipad3, mp3, caf, wav); else false.
bool index_tier_of(const char *file_name, char *tier, size_t n);
bool index_base_tier(const char *tier);   // one Lite takes anyway
