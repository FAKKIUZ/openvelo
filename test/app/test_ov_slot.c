/* Host test of app/main/ov_slot.c. SPDX-License-Identifier: GPL-3.0-or-later */
#include <assert.h>
#include <stdio.h>
#include <string.h>
#include <unistd.h>
#include "ov_slot.h"

static const char *A = "ov_slot_test-a.bin", *B = "ov_slot_test-b.bin";

static void damage(const char *path, long off, int truncate_to)
{
    if (truncate_to >= 0) { assert(truncate(path, truncate_to) == 0); return; }
    FILE *f = fopen(path, "r+b");
    assert(f && fseek(f, off, SEEK_SET) == 0);
    int c = fgetc(f);
    assert(c != EOF && fseek(f, off, SEEK_SET) == 0);
    fputc(c ^ 1, f);
    fclose(f);
}

static void expect(const char *want)
{
    char got[32] = "";
    size_t n = ov_slot_load(A, B, got, sizeof got);
    assert(n == (want ? strlen(want) + 1 : 0));
    if (want) assert(!strcmp(got, want));
}

int main(int argc, char **argv)
{
    assert(argc == 2 && chdir(argv[1]) == 0);   /* a scratch directory */
    remove(A); remove(B);
    expect(NULL);
    assert(ov_slot_save(A, B, "one", 4));   expect("one");     /* slot A */
    assert(ov_slot_save(A, B, "two", 4));   expect("two");     /* slot B */
    assert(ov_slot_save(A, B, "three", 6)); expect("three");   /* slot A */
    damage(A, 17, -1);                      expect("two");     /* bad CRC: older slot */
    assert(ov_slot_save(A, B, "four", 5));  expect("four");    /* rewrites the bad one, keeps "two" */
    damage(A, 0, 10);                       expect("two");     /* half-written slot */
    damage(B, 4, -1);                       expect(NULL);      /* both bad (sequence is under the CRC) */
    assert(ov_slot_save(A, B, "five", 5));  expect("five");
    char big[OV_SLOT_MAX + 1] = {0}, small[2], got_any[32];
    assert(!ov_slot_save(A, B, big, sizeof big) && !ov_slot_save(A, B, big, 0));
    assert(ov_slot_load(A, B, small, sizeof small) == 0);      /* does not fit */
    assert(!ov_slot_save("no/such/a", "no/such/b", "x", 2));
    remove(A); remove(B);

    /* a file that cannot be read is not the same as one that is not there */
    bool failed = true;
    assert(ov_slot_load_checked(A, B, got_any, sizeof got_any, &failed) == 0 && !failed);     /* missing */
    assert(ov_slot_load_checked(".", B, got_any, sizeof got_any, &failed) == 0 && failed);    /* opens, does not read */
    assert(ov_slot_save(A, B, "six", 4));
    char under[64];
    snprintf(under, sizeof under, "%s/x", A);
    assert(ov_slot_load_checked(under, B, got_any, sizeof got_any, &failed) == 0 && failed);  /* does not open */
    assert(ov_slot_load_checked(A, ".", got_any, sizeof got_any, &failed) == 4 && failed);    /* read, but the other may be newer */
    assert(!ov_slot_save(A, ".", "seven", 6) && !ov_slot_save(".", A, "seven", 6));
    expect("six");                                             /* not touched */
    damage(A, 17, -1);
    assert(ov_slot_load_checked(A, B, got_any, sizeof got_any, &failed) == 0 && !failed);     /* damaged: nothing to save */
    remove(A);

    const char *F = "ov_file_test.json";
    char got[16] = "";
    remove(F); remove("ov_file_test.json.old"); remove("ov_file_test.json.new");
    assert(ov_file_read(F, got, sizeof got) == 0);
    assert(ov_file_replace(F, "first", 5) && ov_file_read(F, got, sizeof got) == 5 && !memcmp(got, "first", 5));
    assert(ov_file_replace(F, "second", 6) && ov_file_read(F, got, sizeof got) == 6 && !memcmp(got, "second", 6));
    assert(ov_file_read("ov_file_test.json.old", got, sizeof got) == 5 && !memcmp(got, "first", 5));
    assert(ov_file_replace(F, "third", 5));            /* an older .old is replaced */
    assert(ov_file_read("ov_file_test.json.old", got, sizeof got) == 6);
    assert(ov_file_read(F, got, 4) == 0);              /* larger than the buffer */
    assert(!ov_file_replace("no/such/file", "x", 1));
    remove(F); remove("ov_file_test.json.old");
    puts("test_ov_slot: ok");
    return 0;
}
