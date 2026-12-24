#ifndef NI29_FOCUS_H
#define NI29_FOCUS_H
extern const unsigned char *HintBase;
enum HintResult {
    H_EQUIPPED, H_LIST, H_NATIVE, H_CALLER, H_ID, H_OWNER, H_SELECTOR, H_ENTRY,
    H_STANCE, H_EQUIP_MISMATCH, H_CANDIDATE_MISMATCH, H_UNSTABLE, H_FAULT, H_RESULTS
};
extern volatile long HintCount[H_RESULTS];
int ShouldHide(const unsigned char *frame, unsigned hint, unsigned sid,
               const unsigned char *row, const void *panel);
#endif
