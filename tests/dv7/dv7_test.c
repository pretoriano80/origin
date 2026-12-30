/* Dolby Vision profile 7 played as it is: kept when the TV shows it so, converted when it doesn't (src/core/dv7.h) */
#include "core/dv7.h"
#include <stdio.h>
static int bad;
#define CK(what, x) ((x) ? printf("ok   %s\n", what) : (bad++, printf("FAIL %s\n", what)))
int main(void) {
  double t = 0;
  CK("Dolby Vision is kept at once", dv7_judge(1, 1, 100, &t) == DV7_KEEP);
  t = 0;
  CK("not playing yet: waits", dv7_judge(0, -1, 100, &t) == DV7_WAIT && t == 0);
  CK("HDR10 at first: waits", dv7_judge(1, 0, 101, &t) == DV7_WAIT);
  CK("then Dolby Vision: kept", dv7_judge(1, 1, 102, &t) == DV7_KEEP);
  CK("HDR10 for three seconds: converted", dv7_judge(1, 0, 104, &t) == DV7_CONVERT);
  t = 0;
  dv7_judge(1, 0, 100, &t);
  dv7_judge(0, -1, 102, &t);
  CK("a pause starts the wait again", dv7_judge(1, 0, 110, &t) == DV7_WAIT && dv7_judge(1, 0, 113, &t) == DV7_CONVERT);
  t = 0;
  dv7_judge(1, -1, 100, &t);
  CK("a TV that says nothing: waits longer", dv7_judge(1, -1, 114, &t) == DV7_WAIT);
  CK("then converted", dv7_judge(1, -1, 115, &t) == DV7_CONVERT);
  return bad != 0;
}
