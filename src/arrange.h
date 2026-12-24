#pragma once
// Puts the user's own content files where TSTO Vita looks for them, and says what is missing.
//
//   <data>/dlc/DLCIndex.zip                 names the index of each version of the game
//   <data>/dlc/DLCIndex-v4_69_....zip       the index of 4.69: it lists the packages
//   <data>/dlc/GROUP/NAME.zip               a package
//
// The user copies the files to any place under <data> (ux0:data/tsto-vita), or to a folder beside it whose name has
// "tsto", "simpsons", "tapped" or "dlc" in it. Which package a file is, its name says; whether it is whole and the
// right one, the CRC32 that the index gives for the list inside it. Nothing is deleted and nothing is fetched:
//   - a file that isn't where it belongs is moved there;
//   - a damaged one that is in the way of a whole one goes to <data>/_damaged/;
//   - second copies, and files the game doesn't use on the Vita, stay where they are.
// Afterwards missing-content.txt lists what isn't there (TSTO Vita writes the same list), and content-report.txt
// what was done.
#include <stdbool.h>
#include <stddef.h>

typedef enum { ARRANGE_OK, ARRANGE_STOPPED, ARRANGE_NO_MASTER, ARRANGE_NO_INDEX, ARRANGE_NO_MEMORY } ArrangeEnd;

typedef struct {
    ArrangeEnd end;
    char index[160];             // the index that is needed (ARRANGE_NO_INDEX), or was used
    int files;                   // .zip files found
    int total;                   // packages the game uses
    int in_place, moved;         // whole, and where they belong
    int installed;               // no file, but the game has it unpacked already
    int missing;                 // neither, of which
    int damaged;                 //   there is only a damaged file
    int other_size;              //   there is only one for another size of screen
    int not_moved;               // whole, but moving it failed (counted as missing too)
    int not_used;                // files that the game doesn't use on the Vita
    int copies;                  // second copies
    char (*names)[140];          // the missing ones, "GROUP/NAME.zip", missing of them; free with arrange_free()
} ArrangeResult;

// Called often; false: stop. What is done stays done.
typedef bool (*ArrangeProgress)(const char *what, float fraction, void *user);

// move: false only looks.
void arrange(const char *data, bool move, ArrangeProgress progress, void *user, ArrangeResult *r);
void arrange_free(ArrangeResult *r);
