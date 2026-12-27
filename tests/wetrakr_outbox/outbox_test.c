#include "core/wetrakr_outbox.h"
#include "core/wetrakr_outbox_store.h"
#include <unistd.h>
#include <stdlib.h>
#include <assert.h>
#include <stdio.h>
#include <string.h>
static cJSON *parse(const char *s){cJSON *v=cJSON_Parse(s);assert(v);return v;}
static void test_scope_order_persistence_and_ack(void){
 WetrakrOutbox *o=wetrakr_outbox_new();assert(o);cJSON *ids=parse("{\"imdb\":\"tt1234567\",\"tmdb\":42}");char a[WETRAKR_OUTBOX_KEY_CAP],b[WETRAKR_OUTBOX_KEY_CAP];
 assert(wetrakr_outbox_enqueue(o,"stremio|user1","scope1","movie","add",ids,0,0,"2026-12-24T10:00:00.000Z",a));
 assert(wetrakr_outbox_enqueue(o,"nuvio|user2|profile:2","scope2","episode","remove_planning",ids,1,2,NULL,b));
 assert(strcmp(a,b));assert(wetrakr_outbox_count(o)==2);
 cJSON *one=wetrakr_outbox_peek(o,"nuvio|user2|profile:2","scope2");assert(one);assert(!strcmp(cJSON_GetStringValue(cJSON_GetObjectItemCaseSensitive(one,"key")),b));cJSON_Delete(one);
 cJSON *json=wetrakr_outbox_to_json(o);assert(json&&wetrakr_outbox_validate_json(json));WetrakrOutbox *restored=wetrakr_outbox_from_json(json);assert(restored&&wetrakr_outbox_count(restored)==2);
 assert(wetrakr_outbox_ack(restored,a));assert(wetrakr_outbox_count(restored)==1);assert(!wetrakr_outbox_ack(restored,a));
 cJSON_Delete(json);cJSON_Delete(ids);wetrakr_outbox_free(restored);wetrakr_outbox_free(o);
}
static void test_reject_bad_identity_and_action(void){WetrakrOutbox *o=wetrakr_outbox_new();cJSON *ids=parse("{}");char k[WETRAKR_OUTBOX_KEY_CAP];assert(!wetrakr_outbox_enqueue(o,"origin","scope","movie","add",ids,0,0,"2026-12-24T10:00:00Z",k));cJSON_Delete(ids);ids=parse("{\"imdb\":\"tt1234567\"}");assert(!wetrakr_outbox_enqueue(o,"origin","scope","movie","delete",ids,0,0,NULL,k));assert(!wetrakr_outbox_enqueue(o,"origin","scope","episode","add",ids,-1,0,"2026-12-24T10:00:00Z",k));cJSON_Delete(ids);wetrakr_outbox_free(o);}
static void test_payload_shapes_and_response_confirmation(void) {
  WetrakrOutbox *o=wetrakr_outbox_new(); assert(o);
  cJSON *ids=parse("{\"imdb\":\"tt1234567\",\"tmdb\":42}");
  char key[WETRAKR_OUTBOX_KEY_CAP], movie_key[WETRAKR_OUTBOX_KEY_CAP];
  assert(wetrakr_outbox_enqueue(o,"stremio|u","scope","movie","add",ids,0,0,"2026-12-24T10:00:00Z",key));
  cJSON *item=wetrakr_outbox_peek(o,"stremio|u","scope"); int is_remove=0,is_delete_play=0;
  cJSON *body=wetrakr_outbox_build_payload(item,&is_remove,&is_delete_play);
  assert(body&&!is_remove&&!is_delete_play);
  snprintf(movie_key,sizeof movie_key,"%s",key);
  assert(cJSON_IsArray(cJSON_GetObjectItemCaseSensitive(body,"movies")));
  assert(cJSON_IsTrue(cJSON_GetObjectItemCaseSensitive(body,"allow_rewatch")));
  cJSON *ok=parse("{\"added\":{\"plays\":{\"movies\":[{\"play_id\":\"p1\"}]}}}");
  assert(wetrakr_outbox_response_confirmed(ok,"add"));
  cJSON *bad=parse("{\"added\":{\"plays\":{\"movies\":[{\"play_id\":\"p1\"}]}},\"errored\":{\"movies\":[{\"reason\":\"bad\"}]}}");
  assert(!wetrakr_outbox_response_confirmed(bad,"add"));
  cJSON *duplicate=parse("{\"errored\":{\"movies\":[{\"reason\":\"Already added!\"}]}}");
  assert(wetrakr_outbox_response_confirmed(duplicate,"add"));
  cJSON *already=parse("{\"existing\":{\"watched\":{\"movies\":1}}}");
  assert(wetrakr_outbox_response_confirmed(already,"add"));
  cJSON_Delete(duplicate);cJSON_Delete(bad);cJSON_Delete(ok);cJSON_Delete(already);cJSON_Delete(body);cJSON_Delete(item);
  char ep_key[WETRAKR_OUTBOX_KEY_CAP];
  assert(wetrakr_outbox_enqueue(o,"stremio|u","scope","episode","remove_planning",ids,2,4,NULL,ep_key));
  item=wetrakr_outbox_peek(o,"stremio|u","scope");
  /* Peek returns the oldest item, so acknowledge the movie before checking episode. */
  assert(wetrakr_outbox_ack(o,movie_key)==1);
  cJSON_Delete(item); item=wetrakr_outbox_peek(o,"stremio|u","scope");
  body=wetrakr_outbox_build_payload(item,&is_remove,&is_delete_play);
  assert(body&&is_remove&&!is_delete_play&&cJSON_IsArray(cJSON_GetObjectItemCaseSensitive(body,"shows")));
  cJSON *removed=parse("{\"removed\":{\"planning\":{\"episodes\":{\"removed\":1}}}}");
  assert(wetrakr_outbox_response_confirmed(removed,"remove_planning"));
  cJSON *nothing=parse("{\"errored\":{\"episodes\":[{\"reason\":\"nothing to remove\"}]}}");
  assert(wetrakr_outbox_response_confirmed(nothing,"remove_planning"));
  cJSON *already_planning=parse("{\"existing\":{\"planning\":{\"episodes\":1}}}");
  assert(!wetrakr_outbox_response_confirmed(already_planning,"remove_planning"));
  cJSON_Delete(already_planning);cJSON_Delete(removed);cJSON_Delete(nothing);cJSON_Delete(body);cJSON_Delete(item);
  assert(wetrakr_outbox_ack(o,ep_key)==1);
  /* drop: watched -> dropped (add-style operation to /sync/tracking) */
  cJSON *ids2=parse("{\"imdb\":\"tt7654321\"}");
  char drop_key[WETRAKR_OUTBOX_KEY_CAP];
  assert(wetrakr_outbox_enqueue_drop(o,"stremio|u","scope","movie",ids2,0,0,drop_key));
  item=wetrakr_outbox_peek(o,"stremio|u","scope");
  body=wetrakr_outbox_build_payload(item,&is_remove,&is_delete_play);
  assert(body&&!is_remove&&!is_delete_play);
  assert(cJSON_IsArray(cJSON_GetObjectItemCaseSensitive(body,"movies")));
  cJSON *dropped=parse("{\"added\":{\"dropped\":{\"movies\":1}}}");
  assert(wetrakr_outbox_response_confirmed(dropped,"drop"));
  cJSON *drop_err=parse("{\"errored\":{\"movies\":[{\"reason\":\"bad\"}]}}");
  assert(!wetrakr_outbox_response_confirmed(drop_err,"drop"));
  cJSON *drop_exists=parse("{\"existing\":{\"dropped\":{\"movies\":1}}}");
  assert(wetrakr_outbox_response_confirmed(drop_exists,"drop"));
  cJSON_Delete(drop_err);cJSON_Delete(dropped);cJSON_Delete(drop_exists);cJSON_Delete(body);cJSON_Delete(item);
  assert(wetrakr_outbox_ack(o,drop_key)==1);
  /* remove_dropped: remove from Dropped (remove-style operation to /sync/tracking/remove) */
  cJSON *ids3=parse("{\"imdb\":\"tt999999\"}");
  char dropped_key[WETRAKR_OUTBOX_KEY_CAP];
  assert(wetrakr_outbox_enqueue_remove_dropped(o,"stremio|u","scope","movie",ids3,0,0,dropped_key));
  item=wetrakr_outbox_peek(o,"stremio|u","scope");
  body=wetrakr_outbox_build_payload(item,&is_remove,&is_delete_play);
  assert(body&&is_remove&&!is_delete_play);
  cJSON *rd_ok=parse("{\"removed\":{\"dropped\":{\"movies\":1}}}");
  assert(wetrakr_outbox_response_confirmed(rd_ok,"remove_dropped"));
  cJSON *rd_nothing=parse("{\"errored\":{\"movies\":[{\"reason\":\"nothing to remove\"}]}}");
  assert(wetrakr_outbox_response_confirmed(rd_nothing,"remove_dropped"));
  cJSON_Delete(rd_ok);cJSON_Delete(rd_nothing);cJSON_Delete(body);cJSON_Delete(item);
  assert(wetrakr_outbox_ack(o,dropped_key)==1);
  /* restore_to_planning: add back to Planning (add-style operation to /sync/tracking) */
  cJSON *ids4=parse("{\"imdb\":\"tt55555\"}");
  char restore_key[WETRAKR_OUTBOX_KEY_CAP];
  assert(wetrakr_outbox_enqueue_restore_to_planning(o,"stremio|u","scope","movie",ids4,0,0,restore_key));
  item=wetrakr_outbox_peek(o,"stremio|u","scope");
  body=wetrakr_outbox_build_payload(item,&is_remove,&is_delete_play);
  assert(body&&!is_remove&&!is_delete_play);
  cJSON *rt_ok=parse("{\"added\":{\"planning\":{\"movies\":1}}}");
  assert(wetrakr_outbox_response_confirmed(rt_ok,"restore_to_planning"));
  cJSON *rt_exists=parse("{\"existing\":{\"planning\":{\"movies\":1}}}");
  assert(wetrakr_outbox_response_confirmed(rt_exists,"restore_to_planning"));
  cJSON_Delete(rt_ok);cJSON_Delete(rt_exists);cJSON_Delete(body);cJSON_Delete(item);
  assert(wetrakr_outbox_ack(o,restore_key)==1);
  /* delete_play: DELETE /sync/tracklogs/{id} */
  cJSON *play_ids=parse("{\"play_id\":\"p1\"}");
  assert(wetrakr_outbox_enqueue_delete_play(o,"stremio|u","scope","movie",play_ids,key));
  item=wetrakr_outbox_peek(o,"stremio|u","scope");
  body=wetrakr_outbox_build_payload(item,&is_remove,&is_delete_play);
  assert(!body&&is_delete_play);
  cJSON *del_ok=parse("{\"success\":true,\"removed\":1}");
  assert(wetrakr_outbox_response_confirmed(del_ok,"delete_play"));
  cJSON *del_gone=parse("{\"success\":false,\"error\":{\"code\":\"TRACKLOG_NOT_FOUND\",\"message\":\"Tracklog not found\"}}");
  assert(!wetrakr_outbox_response_confirmed(del_gone,"delete_play"));
  cJSON_Delete(del_ok);cJSON_Delete(del_gone);cJSON_Delete(body);cJSON_Delete(item);cJSON_Delete(play_ids);
  cJSON_Delete(ids);cJSON_Delete(ids2);cJSON_Delete(ids3);cJSON_Delete(ids4);wetrakr_outbox_free(o);
}

static void test_show_level_tracking_actions(void) {
  WetrakrOutbox *o=wetrakr_outbox_new(); assert(o);
  cJSON *ids=parse("{\"imdb\":\"tt7654321\",\"tmdb\":123}");
  char key[WETRAKR_OUTBOX_KEY_CAP]; int is_remove=0,is_delete_play=0;
  assert(wetrakr_outbox_enqueue_drop(o,"nuvio|u|profile:1","scope","show",ids,0,0,key));
  cJSON *item=wetrakr_outbox_peek(o,"nuvio|u|profile:1","scope");
  cJSON *body=wetrakr_outbox_build_payload(item,&is_remove,&is_delete_play);
  assert(body&&!is_remove&&!is_delete_play);
  const cJSON *shows=cJSON_GetObjectItemCaseSensitive(body,"shows");
  assert(cJSON_GetArraySize(shows)==1);
  assert(!cJSON_GetObjectItemCaseSensitive(body,"movies"));
  assert(!strcmp(cJSON_GetStringValue(cJSON_GetObjectItemCaseSensitive(cJSON_GetArrayItem(shows,0),"status")),"dropped"));
  cJSON_Delete(body); cJSON_Delete(item); assert(wetrakr_outbox_ack(o,key));
  assert(wetrakr_outbox_enqueue_remove_dropped(o,"nuvio|u|profile:1","scope","show",ids,0,0,key));
  item=wetrakr_outbox_peek(o,"nuvio|u|profile:1","scope");
  body=wetrakr_outbox_build_payload(item,&is_remove,&is_delete_play);
  assert(body&&is_remove&&!is_delete_play);
  shows=cJSON_GetObjectItemCaseSensitive(body,"shows");
  assert(cJSON_GetArraySize(shows)==1);
  assert(!strcmp(cJSON_GetStringValue(cJSON_GetObjectItemCaseSensitive(cJSON_GetArrayItem(shows,0),"status")),"dropped"));
  cJSON_Delete(body); cJSON_Delete(item); assert(wetrakr_outbox_ack(o,key));
  assert(wetrakr_outbox_enqueue_restore_to_planning(o,"nuvio|u|profile:1","scope","show",ids,0,0,key));
  item=wetrakr_outbox_peek(o,"nuvio|u|profile:1","scope");
  body=wetrakr_outbox_build_payload(item,&is_remove,&is_delete_play);
  assert(body&&!is_remove&&!is_delete_play);
  shows=cJSON_GetObjectItemCaseSensitive(body,"shows");
  assert(cJSON_GetArraySize(shows)==1);
  assert(!strcmp(cJSON_GetStringValue(cJSON_GetObjectItemCaseSensitive(cJSON_GetArrayItem(shows,0),"status")),"planning"));
  cJSON_Delete(body); cJSON_Delete(item); cJSON_Delete(ids); wetrakr_outbox_free(o);
}

static void test_episode_batch_is_one_nested_write(void) {
  WetrakrOutbox *o=wetrakr_outbox_new(); assert(o);
  cJSON *ids=parse("{\"imdb\":\"tt7654321\"}");
  cJSON *eps=parse("[{\"season\":1,\"episode\":1},{\"season\":1,\"episode\":2},{\"season\":2,\"episode\":1}]");
  char key[WETRAKR_OUTBOX_KEY_CAP];
  assert(wetrakr_outbox_enqueue_episodes(o,"stremio|u","scope","add",ids,eps,"2026-12-24T11:00:00Z",key));
  cJSON *item=wetrakr_outbox_peek(o,"stremio|u","scope"); int is_remove=0,is_delete_play=0;
  cJSON *body=wetrakr_outbox_build_payload(item,&is_remove,&is_delete_play);
  assert(body&&!is_remove&&!is_delete_play);
  const cJSON *shows=cJSON_GetObjectItemCaseSensitive(body,"shows");
  assert(cJSON_GetArraySize(shows)==1);
  const cJSON *seasons=cJSON_GetObjectItemCaseSensitive(cJSON_GetArrayItem(shows,0),"seasons");
  assert(cJSON_GetArraySize(seasons)==2);
  assert(cJSON_GetArraySize(cJSON_GetObjectItemCaseSensitive(cJSON_GetArrayItem(seasons,0),"episodes"))==2);
  assert(cJSON_GetArraySize(cJSON_GetObjectItemCaseSensitive(cJSON_GetArrayItem(seasons,1),"episodes"))==1);
  assert(cJSON_IsTrue(cJSON_GetObjectItemCaseSensitive(body,"allow_rewatch")));
  cJSON_Delete(body);cJSON_Delete(item);cJSON_Delete(eps);cJSON_Delete(ids);wetrakr_outbox_free(o);
}


static void test_unwatch_undoes_latest_play(void) {
  WetrakrOutbox *o=wetrakr_outbox_new(); assert(o);
  cJSON *ids=parse("{\"imdb\":\"tt7654321\",\"tmdb\":123}");
  char key[WETRAKR_OUTBOX_KEY_CAP]; int is_remove=0,is_delete_play=0;
  assert(wetrakr_outbox_enqueue(o,"nuvio|u|profile:1","scope","movie","unwatch",ids,0,0,NULL,key));
  cJSON *item=wetrakr_outbox_peek(o,"nuvio|u|profile:1","scope");
  cJSON *body=wetrakr_outbox_build_payload(item,&is_remove,&is_delete_play);
  assert(body&&!is_remove&&!is_delete_play);
  const cJSON *movies=cJSON_GetObjectItemCaseSensitive(body,"movies");
  assert(cJSON_GetArraySize(movies)==1);
  assert(!strcmp(cJSON_GetStringValue(cJSON_GetObjectItemCaseSensitive(cJSON_GetArrayItem(movies,0),"status")),"watched"));
  cJSON *removed=parse("{\"removed\":{\"watched\":{\"movies\":1}}}");
  assert(wetrakr_outbox_response_confirmed(removed,"unwatch"));
  cJSON *nothing=parse("{\"errored\":{\"movies\":[{\"reason\":\"nothing to remove\"}]}}");
  assert(wetrakr_outbox_response_confirmed(nothing,"unwatch"));
  /* the documented row: the error beside what was sent */
  cJSON *documented=parse("{\"notFound\":{\"movies\":[]},\"errored\":{\"movies\":[{\"ids\":{\"tmdb\":603},\"status\":\"watched\",\"error\":\"Nothing to remove\"}]}}");
  assert(wetrakr_outbox_response_confirmed(documented,"unwatch"));
  assert(!wetrakr_outbox_response_confirmed(documented,"add")&&wetrakr_outbox_response_refused(documented));
  cJSON *unknown=parse("{\"added\":{\"total\":0},\"notFound\":{\"movies\":[{\"ids\":{\"imdb\":\"tt1\"},\"status\":\"watched\"}]}}");
  assert(!wetrakr_outbox_response_confirmed(unknown,"add")&&wetrakr_outbox_response_refused(unknown));
  cJSON *empty=parse("{\"added\":{\"total\":0},\"notFound\":{\"movies\":[]}}");
  assert(!wetrakr_outbox_response_refused(empty)&&!wetrakr_outbox_response_refused(removed)&&!wetrakr_outbox_response_refused(NULL));
  cJSON_Delete(documented); cJSON_Delete(unknown); cJSON_Delete(empty);
  cJSON_Delete(removed); cJSON_Delete(nothing); cJSON_Delete(body); cJSON_Delete(item);
  assert(wetrakr_outbox_ack(o,key));
  cJSON *eps=parse("[{\"season\":1,\"episode\":2},{\"season\":1,\"episode\":3}]");
  assert(wetrakr_outbox_enqueue_episodes(o,"nuvio|u|profile:1","scope","unwatch",ids,eps,NULL,key));
  item=wetrakr_outbox_peek(o,"nuvio|u|profile:1","scope");
  body=wetrakr_outbox_build_payload(item,&is_remove,&is_delete_play);
  assert(body&&!is_remove&&!is_delete_play);
  const cJSON *shows=cJSON_GetObjectItemCaseSensitive(body,"shows");
  assert(cJSON_GetArraySize(shows)==1);
  const cJSON *seasons=cJSON_GetObjectItemCaseSensitive(cJSON_GetArrayItem(shows,0),"seasons");
  assert(cJSON_GetArraySize(seasons)==1);
  assert(cJSON_GetArraySize(cJSON_GetObjectItemCaseSensitive(cJSON_GetArrayItem(seasons,0),"episodes"))==2);
  cJSON_Delete(body); cJSON_Delete(item); cJSON_Delete(eps); cJSON_Delete(ids); wetrakr_outbox_free(o);
}

static void test_async_atomic_store_roundtrip(void) {
  char path[256]; snprintf(path,sizeof path,"/tmp/wetrakr-outbox-store-%ld.json",(long)getpid()); unlink(path);
  cJSON *json=parse("{\"schema\":1,\"next\":1,\"items\":[]}");
  char *raw=cJSON_PrintUnformatted(json); assert(raw);
  assert(wetrakr_outbox_store_start(path,raw));
  free(raw); cJSON_Delete(json);
  int done=0,ok=0;
  for(int i=0;i<200&&!done;i++){done=wetrakr_outbox_store_poll(&ok);if(!done)usleep(1000);}
  assert(done&&ok);
  int status=-1;cJSON *loaded=wetrakr_outbox_store_load(path,&status);
  assert(status==1&&loaded&&cJSON_IsArray(cJSON_GetObjectItemCaseSensitive(loaded,"items")));
  cJSON_Delete(loaded);unlink(path);
}

static void test_remote_account_scope_binding_and_isolation(void) {
  WetrakrOutbox *o=wetrakr_outbox_new();assert(o);
  cJSON *ids=parse("{\"tmdb\":77}");char key[WETRAKR_OUTBOX_KEY_CAP];
  assert(wetrakr_outbox_enqueue(o,"stremio|user","","movie","add",ids,0,0,"2026-12-24T12:00:00Z",key));
  assert(wetrakr_outbox_bind_scope(o,"stremio|user","account-scope-A")==1);
  cJSON *a=wetrakr_outbox_peek(o,"stremio|user","account-scope-A");
  cJSON *b=wetrakr_outbox_peek(o,"stremio|user","account-scope-B");
  assert(a&&!b);
  cJSON_Delete(a);cJSON_Delete(b);cJSON_Delete(ids);wetrakr_outbox_free(o);
}
int main(void){test_scope_order_persistence_and_ack();test_reject_bad_identity_and_action();test_payload_shapes_and_response_confirmation();test_show_level_tracking_actions();test_episode_batch_is_one_nested_write();test_unwatch_undoes_latest_play();test_async_atomic_store_roundtrip();test_remote_account_scope_binding_and_isolation();puts("WeTrakr outbound outbox tests passed");return 0;}
