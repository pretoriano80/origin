/* tests/postcredits: which chapters are scenes during or after the credits, which scenes fit a file, and where "Skip
   credits" goes from the playhead (src/core/postcredits.h), no app. */
#include "core/postcredits.h"
#include <stdio.h>

static int fails;
#define CHECK(c, ...)                             \
  do {                                            \
    if (!(c)) {                                   \
      fails++;                                    \
      printf("FAIL %s:%d: ", __FILE__, __LINE__); \
      printf(__VA_ARGS__);                        \
      printf("\n");                               \
    }                                             \
  } while (0)

static PcScenes scenes(int n, const double (*v)[2]) {
  PcScenes sc = { 0 };
  for (int i = 0; i < n; i++)
    pc_add(&sc, v[i][0], v[i][1]);
  return sc;
}

int main(void) {
  /* chapter names (already lower-cased by the player) */
  CHECK(pc_chapter_is_scene("post-credits scene"), "post-credits scene");
  CHECK(pc_chapter_is_scene("post credits"), "post credits");
  CHECK(pc_chapter_is_scene("mid-credits scene"), "mid-credits scene");
  CHECK(pc_chapter_is_scene("after the credits"), "after the credits");
  CHECK(pc_chapter_is_scene("stinger"), "stinger");
  CHECK(pc_chapter_is_scene("escena post-créditos"), "Spanish");
  CHECK(!pc_chapter_is_scene("end credits"), "the credits themselves are not a scene");
  CHECK(!pc_chapter_is_scene("credits"), "credits");
  CHECK(!pc_chapter_is_scene("next episode preview"), "a preview is not a scene");
  CHECK(!pc_chapter_is_scene("post-credits preview of next episode"), "a preview named with post-credits");
  CHECK(!pc_chapter_is_scene("chapter 12"), "a numbered chapter");
  CHECK(!pc_chapter_is_scene(""), "no name");

  /* does more of the episode come after the credits */
  PcScenes stinger = { 1, { { 1400, 1450 } } }, no = { 0 };
  CHECK(pc_more(&stinger, 1, 1390, 1460, 1300), "a scene ahead");
  CHECK(pc_more(&stinger, 1, 1390, 1460, 1420), "in the scene");
  CHECK(!pc_more(&stinger, 1, 1450, 1460, 1452), "past it");
  CHECK(pc_more(&no, 1, 1290, 1500, 1295), "the credits end long before the file");
  CHECK(!pc_more(&no, 1, 1490, 1500, 1300), "the credits go on to the end");
  CHECK(!pc_more(NULL, 0, 0, 1500, 1300), "nothing marked");

  /* a scene must fit the file */
  CHECK(pc_fits(7200, 7000, 7100), "late scene");
  CHECK(pc_fits(7200, 7100, 7230), "a little past the end is rounding");
  CHECK(!pc_fits(7200, 7100, 7300), "far past the end");
  CHECK(!pc_fits(7200, 600, 700), "early in the film is not a credits scene");
  CHECK(!pc_fits(7200, 7300, 7400), "starts after the end");
  CHECK(pc_title_scene_fits(7200, 7080, 7190), "the title's scene ends with this file");
  CHECK(pc_title_scene_fits(7200, 7150, 7240), "within a minute of the end, either side");
  CHECK(!pc_title_scene_fits(8100, 7080, 7110), "a longer cut: the theatrical cut's scene is mid-film");
  CHECK(!pc_title_scene_fits(6000, 5880, 6100), "a shorter cut");
  CHECK(!pc_title_scene_fits(0, 7080, 7110), "the file's length unknown: not offered");
  CHECK(!pc_title_scene_fits(7200, 7100, 7100), "empty scene");
  CHECK(!pc_fits(7200, 7100, 7100), "empty");
  CHECK(pc_fits(0, 7100, 7200), "length unknown: the source's word");

  /* scenes are kept by start and joined when they touch */
  PcScenes sc = { 0 };
  pc_add(&sc, 7000, 7050);
  pc_add(&sc, 6500, 6540);
  pc_add(&sc, 7040, 7080);
  pc_add(&sc, 7090, 7000); /* backwards: ignored */
  CHECK(sc.n == 2 && sc.v[0].s == 6500 && sc.v[1].s == 7000 && sc.v[1].e == 7080, "sorted and joined: %d", sc.n);
  for (int i = 0; i < 10; i++)
    pc_add(&sc, 100 * i + 1, 100 * i + 2);
  CHECK(sc.n == PC_MAX, "at most %d scenes", PC_MAX);

  /* one scene, credits from 6900 */
  static const double one[][2] = { { 7000, 7050 } };
  PcScenes a = scenes(1, one);
  CHECK(pc_target(&a, 6900, 6899) < 0, "before the credits: no button");
  CHECK(pc_target(&a, 6900, 6900) == 7000, "credits start: jump to the scene");
  CHECK(pc_target(&a, 6900, 6950) == 7000, "during the credits");
  CHECK(pc_target(&a, 6900, 6997) < 0, "the scene is about to start: no button");
  CHECK(pc_target(&a, 6900, 7000) < 0, "in the scene");
  CHECK(pc_target(&a, 6900, 7049) < 0, "in the scene's last second");
  CHECK(pc_target(&a, 6900, 7050) < 0, "after the scene nothing is left");
  CHECK(pc_target(&a, -1, 6950) < 0, "credits start not known: no button");
  CHECK(pc_target(&a, 7010, 7020) < 0, "scene before the credits start: no button");
  CHECK(pc_target(NULL, 6900, 6950) < 0, "no scenes (NULL)");
  PcScenes none = { 0 };
  CHECK(pc_target(&none, 6900, 6950) < 0, "no scenes: playback untouched");

  /* two scenes: the next one each time, none skipped */
  static const double two[][2] = { { 7000, 7030 }, { 7200, 7260 } };
  PcScenes b = scenes(2, two);
  CHECK(pc_target(&b, 6900, 6950) == 7000, "first from the credits");
  CHECK(pc_target(&b, 6900, 7000) < 0, "inside the first");
  CHECK(pc_target(&b, 6900, 7030) == 7200, "after the first: the second");
  CHECK(pc_target(&b, 6900, 7100) == 7200, "between them");
  CHECK(pc_target(&b, 6900, 7200) < 0, "inside the second");
  CHECK(pc_target(&b, 6900, 7260) < 0, "after the last");
  /* a seek past the first scene still offers the second */
  CHECK(pc_target(&b, 6900, 7150) == 7200, "seeked past the first");

  /* the card with the next episode: a file of 1500 s, the last 15 of them late */
#define CARD(sc, marked, ce, t) pc_card(sc, marked, ce, 1500, t, (marked) ? (t) >= 1200 : (t) >= 1485, (t) >= 1485)
  CHECK(CARD(&none, 0, 0, 1400) == 0 && CARD(&none, 0, 0, 1485) == 2, "nothing marked: the last seconds");
  CHECK(CARD(&none, 1, 1500, 1200) == 2, "credits to the end: it counts from their start");
  CHECK(CARD(&none, 1, 1440, 1200) == 2, "a preview of a minute after them: the same");
  CHECK(CARD(&none, 1, 1290, 1199) == 0, "before the credits");
  CHECK(CARD(&none, 1, 1290, 1200) == 1, "more of the episode after the credits: no countdown");
  CHECK(CARD(&none, 1, 1290, 1290) == 0, "... past them the card is away");
  CHECK(CARD(&none, 1, 1290, 1485) == 2, "... and counts at the end of the file");
  static const double last[][2] = { { 1300, 1500 } }, mid[][2] = { { 1300, 1350 } };
  PcScenes l = scenes(1, last), m = scenes(1, mid);
  CHECK(CARD(&l, 1, 1500, 1200) == 1, "a scene ahead: no countdown");
  CHECK(CARD(&l, 1, 1290, 1297) == 0 && CARD(&l, 1, 1290, 1400) == 0, "in the scene the card is away");
  CHECK(CARD(&l, 1, 1290, 1490) == 0, "... to its last second");
  CHECK(CARD(&m, 1, 1500, 1250) == 1 && CARD(&m, 1, 1500, 1320) == 0, "a scene inside the credits");
  CHECK(CARD(&m, 1, 1500, 1350) == 2, "... after the last one it counts");
  CHECK(CARD(&m, 0, 0, 1250) == 0, "a scene with no credits marked: as with nothing marked");

  if (fails)
    printf("%d FAILED\n", fails);
  else
    printf("postcredits: all passed\n");
  return fails != 0;
}
