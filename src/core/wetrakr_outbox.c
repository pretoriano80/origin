#include "core/wetrakr_outbox.h"
#include <stdio.h>
#include <stdlib.h>
#include <limits.h>
#include <strings.h>
#include <string.h>

struct WetrakrOutbox { cJSON *items; unsigned long long next; };
static const cJSON *get(const cJSON *o,const char *k){return cJSON_GetObjectItemCaseSensitive((cJSON *)o,k);}
static int text(const cJSON *v,size_t max){return cJSON_IsString(v)&&v->valuestring&&v->valuestring[0]&&strlen(v->valuestring)<max;}
static int action_valid(const char *t);
static int valid_item(const cJSON *v) {
  const cJSON *key=get(v,"key"),*origin=get(v,"origin"),*remote=get(v,"remote_scope"),*type=get(v,"type"),*action=get(v,"action"),*ids=get(v,"ids"),*at=get(v,"tracked_at"),*sn=get(v,"season"),*ep=get(v,"episode"),*eps=get(v,"episodes");
  if(!cJSON_IsObject(v)||!text(key,WETRAKR_OUTBOX_KEY_CAP)||!text(origin,256)||!cJSON_IsString(remote)||!remote->valuestring||strlen(remote->valuestring)>=65||!text(type,16)||!text(action,32)||!cJSON_IsObject(ids)||!cJSON_GetArraySize(ids))return 0;
  if(strcmp(type->valuestring,"movie")&&strcmp(type->valuestring,"show")&&strcmp(type->valuestring,"episode")&&strcmp(type->valuestring,"episodes"))return 0;
  if(strcmp(action->valuestring,"add")&&strcmp(action->valuestring,"drop")&&strcmp(action->valuestring,"remove_planning")&&strcmp(action->valuestring,"remove_dropped")&&strcmp(action->valuestring,"restore_to_planning")&&strcmp(action->valuestring,"delete_play")&&strcmp(action->valuestring,"unwatch"))return 0;
  if(!strcmp(type->valuestring,"episodes")&&!strcmp(action->valuestring,"delete_play"))return 0;
  if(!cJSON_IsNumber(sn)||!cJSON_IsNumber(ep)||sn->valuedouble<0||ep->valuedouble<0||sn->valuedouble!=(double)(int)sn->valuedouble||ep->valuedouble!=(double)(int)ep->valuedouble)return 0;
  if(!strcmp(type->valuestring,"episode")&&(sn->valuedouble<0||ep->valuedouble<1))return 0;
  if(!strcmp(type->valuestring,"episodes")) {
    if(!cJSON_IsArray(eps)||cJSON_GetArraySize(eps)<1||cJSON_GetArraySize(eps)>2048)return 0;
    const cJSON *x; cJSON_ArrayForEach(x,eps) {
      const cJSON *xs=get(x,"season"),*xe=get(x,"episode");
      if(!cJSON_IsObject(x)||!cJSON_IsNumber(xs)||!cJSON_IsNumber(xe)||xs->valuedouble<0||xe->valuedouble<1||xs->valuedouble!=(double)(int)xs->valuedouble||xe->valuedouble!=(double)(int)xe->valuedouble)return 0;
      const cJSON *prior; for(prior=eps->child;prior!=x;prior=prior->next)
        if(cJSON_GetNumberValue(get(prior,"season"))==xs->valuedouble&&cJSON_GetNumberValue(get(prior,"episode"))==xe->valuedouble)return 0;
    }
  } else if(eps) return 0;
  if(!strcmp(action->valuestring,"add")&&!text(at,48))return 0;
  if(!strcmp(action->valuestring,"drop")&&at&&!cJSON_IsNull(at))return 0;
  if((!strcmp(action->valuestring,"remove_planning")||!strcmp(action->valuestring,"remove_dropped")||!strcmp(action->valuestring,"restore_to_planning")||!strcmp(action->valuestring,"delete_play"))&&at&&!cJSON_IsNull(at))return 0;
  return 1;
}
WetrakrOutbox *wetrakr_outbox_new(void){WetrakrOutbox *o=calloc(1,sizeof *o);if(!o)return NULL;o->items=cJSON_CreateArray();o->next=1;if(!o->items){free(o);return NULL;}return o;}
int wetrakr_outbox_validate_json(const cJSON *j){const cJSON *schema=get(j,"schema"),*next=get(j,"next"),*items=get(j,"items");if(!cJSON_IsObject(j)||!cJSON_IsNumber(schema)||schema->valuedouble!=1||!cJSON_IsNumber(next)||next->valuedouble<1||next->valuedouble!=(double)(unsigned long long)next->valuedouble||!cJSON_IsArray(items)||(unsigned)cJSON_GetArraySize(items)>WETRAKR_OUTBOX_MAX)return 0;const cJSON *v;cJSON_ArrayForEach(v,items){if(!valid_item(v))return 0;const cJSON *prior;for(prior=items->child;prior!=v;prior=prior->next)if(!strcmp(cJSON_GetStringValue(get(prior,"key")),cJSON_GetStringValue(get(v,"key"))))return 0;}return 1;}
WetrakrOutbox *wetrakr_outbox_from_json(const cJSON *j){if(!wetrakr_outbox_validate_json(j))return NULL;WetrakrOutbox *o=calloc(1,sizeof *o);if(!o)return NULL;o->items=cJSON_Duplicate(get(j,"items"),1);o->next=(unsigned long long)cJSON_GetNumberValue(get(j,"next"));if(!o->items){free(o);return NULL;}return o;}
void wetrakr_outbox_free(WetrakrOutbox *o){if(o){cJSON_Delete(o->items);free(o);}}
cJSON *wetrakr_outbox_to_json(const WetrakrOutbox *o){if(!o||!o->items)return NULL;cJSON *j=cJSON_CreateObject(),*items=cJSON_Duplicate(o->items,1);if(!j||!items||!cJSON_AddNumberToObject(j,"schema",1)||!cJSON_AddNumberToObject(j,"next",(double)o->next)||!cJSON_AddItemToObject(j,"items",items)){cJSON_Delete(items);cJSON_Delete(j);return NULL;}return j;}
int wetrakr_outbox_enqueue(WetrakrOutbox *o,const char *origin,const char *remote_scope,const char *type,const char *action,const cJSON *ids,int season,int episode,const char *at,char key[WETRAKR_OUTBOX_KEY_CAP]) {
  if (!o || !origin || !*origin || strlen(origin) >= 256 || !remote_scope || strlen(remote_scope) >= 65 || !type || !action ||
      !cJSON_IsObject(ids) || !cJSON_GetArraySize(ids) || o->next == 0 ||
      o->next == ULLONG_MAX || (unsigned)cJSON_GetArraySize(o->items) >= WETRAKR_OUTBOX_MAX)
    return 0;
  if ((strcmp(type,"movie") && strcmp(type,"show") && strcmp(type,"episode")) ||
      (strcmp(action,"add") && strcmp(action,"drop") && strcmp(action,"remove_planning") && strcmp(action,"remove_dropped") && strcmp(action,"restore_to_planning") && strcmp(action,"delete_play") && strcmp(action,"unwatch")) ||
      (!strcmp(type,"episode") && (season < 0 || episode < 1)) ||
      (!strcmp(action,"add") && (!at || !*at)) ||
      ((!strcmp(action,"drop") || !strcmp(action,"remove_planning") || !strcmp(action,"remove_dropped") || !strcmp(action,"restore_to_planning") || !strcmp(action,"delete_play") || !strcmp(action,"unwatch")) && at && *at)) return 0;
  cJSON *v = cJSON_CreateObject();
  cJSON *copy = cJSON_Duplicate(ids, 1);
  char k[WETRAKR_OUTBOX_KEY_CAP];
  snprintf(k, sizeof k, "%llx", o->next);
  if (!v || !copy) { cJSON_Delete(v); cJSON_Delete(copy); return 0; }
  if (!cJSON_AddStringToObject(v,"key",k) || !cJSON_AddStringToObject(v,"origin",origin) ||
      !cJSON_AddStringToObject(v,"remote_scope",remote_scope) ||
      !cJSON_AddStringToObject(v,"type",type) || !cJSON_AddStringToObject(v,"action",action) ||
      !cJSON_AddNumberToObject(v,"season",season) || !cJSON_AddNumberToObject(v,"episode",episode)) {
    cJSON_Delete(v); cJSON_Delete(copy); return 0;
  }
  if (!cJSON_AddItemToObject(v,"ids",copy)) { cJSON_Delete(v); cJSON_Delete(copy); return 0; }
  copy = NULL; /* owned by v */
  int date_ok = at && *at ? cJSON_AddStringToObject(v,"tracked_at",at) != NULL :
                            cJSON_AddNullToObject(v,"tracked_at") != NULL;
  if (!date_ok || !valid_item(v) || !cJSON_AddItemToArray(o->items,v)) {
    cJSON_Delete(v); return 0;
  }
  o->next++;
  if (key) snprintf(key, WETRAKR_OUTBOX_KEY_CAP, "%s", k);
  return 1;
}

int wetrakr_outbox_enqueue_episodes(WetrakrOutbox *o,const char *origin,const char *remote_scope,const char *action,const cJSON *ids,const cJSON *episodes,const char *at,char key[WETRAKR_OUTBOX_KEY_CAP]) {
  if(!o||!origin||!*origin||strlen(origin)>=256||!remote_scope||strlen(remote_scope)>=65||!action||!cJSON_IsObject(ids)||!cJSON_GetArraySize(ids)||
     !cJSON_IsArray(episodes)||cJSON_GetArraySize(episodes)<1||cJSON_GetArraySize(episodes)>2048||
     (strcmp(action,"add")&&strcmp(action,"drop")&&strcmp(action,"remove_planning")&&strcmp(action,"remove_dropped")&&strcmp(action,"restore_to_planning")&&strcmp(action,"unwatch"))||
     (!strcmp(action,"add")&&(!at||!*at))||((!strcmp(action,"drop")||!strcmp(action,"remove_planning")||!strcmp(action,"remove_dropped")||!strcmp(action,"restore_to_planning")||!strcmp(action,"unwatch"))&&at&&*at)||
     (unsigned)cJSON_GetArraySize(o->items)>=WETRAKR_OUTBOX_MAX||o->next==0||o->next==ULLONG_MAX)return 0;
  cJSON *v=cJSON_CreateObject(),*copyIds=cJSON_Duplicate(ids,1),*copyEps=cJSON_Duplicate(episodes,1);char k[WETRAKR_OUTBOX_KEY_CAP];snprintf(k,sizeof k,"%llx",o->next);
  if(!v||!copyIds||!copyEps){cJSON_Delete(v);cJSON_Delete(copyIds);cJSON_Delete(copyEps);return 0;}
  if(!cJSON_AddStringToObject(v,"key",k)||!cJSON_AddStringToObject(v,"origin",origin)||!cJSON_AddStringToObject(v,"remote_scope",remote_scope)||
     !cJSON_AddStringToObject(v,"type","episodes")||!cJSON_AddStringToObject(v,"action",action)||
     !cJSON_AddNumberToObject(v,"season",0)||!cJSON_AddNumberToObject(v,"episode",0))goto fail;
  if(!cJSON_AddItemToObject(v,"ids",copyIds))goto fail;
  copyIds=NULL;
  if(!cJSON_AddItemToObject(v,"episodes",copyEps))goto fail;
  copyEps=NULL;
  if(at&&*at){if(!cJSON_AddStringToObject(v,"tracked_at",at))goto fail;}else if(!cJSON_AddNullToObject(v,"tracked_at"))goto fail;
  if(!valid_item(v)||!cJSON_AddItemToArray(o->items,v))goto fail;
  o->next++;if(key)snprintf(key,WETRAKR_OUTBOX_KEY_CAP,"%s",k);return 1;
fail:cJSON_Delete(v);cJSON_Delete(copyIds);cJSON_Delete(copyEps);return 0;
}

/* Queue a local drop (mark watched as dropped) for a movie or single episode. */
int wetrakr_outbox_enqueue_drop(WetrakrOutbox *o,const char *origin,const char *remote_scope,const char *type,const cJSON *ids,int season,int episode,char key[WETRAKR_OUTBOX_KEY_CAP]) {
  if(!o||!origin||!*origin||strlen(origin)>=256||!remote_scope||strlen(remote_scope)>=65||!type||!action_valid(type)||
     !cJSON_IsObject(ids)||!cJSON_GetArraySize(ids)||o->next==0||o->next==ULLONG_MAX||
     (unsigned)cJSON_GetArraySize(o->items)>=WETRAKR_OUTBOX_MAX)return 0;
  cJSON *v=cJSON_CreateObject(),*copy=cJSON_Duplicate(ids,1);char k[WETRAKR_OUTBOX_KEY_CAP];snprintf(k,sizeof k,"%llx",o->next);
  if(!v||!copy){cJSON_Delete(v);cJSON_Delete(copy);return 0;}
  if(!cJSON_AddStringToObject(v,"key",k)||!cJSON_AddStringToObject(v,"origin",origin)||
     !cJSON_AddStringToObject(v,"remote_scope",remote_scope)||!cJSON_AddStringToObject(v,"type",type)||
     !cJSON_AddStringToObject(v,"action","drop")||!cJSON_AddNumberToObject(v,"season",season)||
     !cJSON_AddNumberToObject(v,"episode",episode)){cJSON_Delete(v);cJSON_Delete(copy);return 0;}
  if(!cJSON_AddItemToObject(v,"ids",copy)){cJSON_Delete(v);cJSON_Delete(copy);return 0;}
  copy=NULL;
  if(!cJSON_AddNullToObject(v,"tracked_at")){cJSON_Delete(v);return 0;}
  if(!valid_item(v)||!cJSON_AddItemToArray(o->items,v)){cJSON_Delete(v);return 0;}
  o->next++;if(key)snprintf(key,WETRAKR_OUTBOX_KEY_CAP,"%s",k);return 1;
}

/* Queue a delete of one specific play (identified by play_id in ids). */
int wetrakr_outbox_enqueue_delete_play(WetrakrOutbox *o,const char *origin,const char *remote_scope,const char *type,const cJSON *ids,char key[WETRAKR_OUTBOX_KEY_CAP]) {
  if(!o||!origin||!*origin||strlen(origin)>=256||!remote_scope||strlen(remote_scope)>=65||!type||
     (strcmp(type,"movie")&&strcmp(type,"episode"))||!cJSON_IsObject(ids)||!cJSON_GetArraySize(ids)||
     o->next==0||o->next==ULLONG_MAX||(unsigned)cJSON_GetArraySize(o->items)>=WETRAKR_OUTBOX_MAX)return 0;
  cJSON *v=cJSON_CreateObject(),*copy=cJSON_Duplicate(ids,1);char k[WETRAKR_OUTBOX_KEY_CAP];snprintf(k,sizeof k,"%llx",o->next);
  if(!v||!copy){cJSON_Delete(v);cJSON_Delete(copy);return 0;}
  if(!cJSON_AddStringToObject(v,"key",k)||!cJSON_AddStringToObject(v,"origin",origin)||
     !cJSON_AddStringToObject(v,"remote_scope",remote_scope)||!cJSON_AddStringToObject(v,"type",type)||
     !cJSON_AddStringToObject(v,"action","delete_play")||!cJSON_AddNumberToObject(v,"season",0)||
     !cJSON_AddNumberToObject(v,"episode",0)){cJSON_Delete(v);cJSON_Delete(copy);return 0;}
  if(!cJSON_AddItemToObject(v,"ids",copy)){cJSON_Delete(v);cJSON_Delete(copy);return 0;}
  copy=NULL;
  if(!cJSON_AddNullToObject(v,"tracked_at")){cJSON_Delete(v);return 0;}
  if(!valid_item(v)||!cJSON_AddItemToArray(o->items,v)){cJSON_Delete(v);return 0;}
  o->next++;if(key)snprintf(key,WETRAKR_OUTBOX_KEY_CAP,"%s",k);return 1;
}

/* Queue removal from WeTrakr Planning (status: planning) for a movie or single episode. */
int wetrakr_outbox_enqueue_remove_planning(WetrakrOutbox *o,const char *origin,const char *remote_scope,const char *type,const cJSON *ids,int season,int episode,char key[WETRAKR_OUTBOX_KEY_CAP]) {
  return wetrakr_outbox_enqueue(o,origin,remote_scope,type,"remove_planning",ids,season,episode,NULL,key);
}

/* Queue removal from WeTrakr Dropped (status: dropped) for a movie or single episode. */
int wetrakr_outbox_enqueue_remove_dropped(WetrakrOutbox *o,const char *origin,const char *remote_scope,const char *type,const cJSON *ids,int season,int episode,char key[WETRAKR_OUTBOX_KEY_CAP]) {
  return wetrakr_outbox_enqueue(o,origin,remote_scope,type,"remove_dropped",ids,season,episode,NULL,key);
}

/* Queue restore from Dropped back to Planning (status: planning) for a movie or single episode. */
int wetrakr_outbox_enqueue_restore_to_planning(WetrakrOutbox *o,const char *origin,const char *remote_scope,const char *type,const cJSON *ids,int season,int episode,char key[WETRAKR_OUTBOX_KEY_CAP]) {
  return wetrakr_outbox_enqueue(o,origin,remote_scope,type,"restore_to_planning",ids,season,episode,NULL,key);
}

static int action_valid(const char *t){return !strcmp(t,"movie")||!strcmp(t,"show")||!strcmp(t,"episode")||!strcmp(t,"episodes");}

cJSON *wetrakr_outbox_peek(const WetrakrOutbox *o,const char *origin,const char *remote_scope){if(!o||!origin||!remote_scope)return NULL;const cJSON *v;cJSON_ArrayForEach(v,o->items)if(!strcmp(cJSON_GetStringValue(get(v,"origin")),origin)&&!strcmp(cJSON_GetStringValue(get(v,"remote_scope")),remote_scope))return cJSON_Duplicate(v,1);return NULL;}
size_t wetrakr_outbox_bind_scope(WetrakrOutbox *o,const char *origin,const char *remote_scope){
  if(!o||!origin||!remote_scope||!*remote_scope||strlen(remote_scope)>=65)return 0;
  size_t changed=0;int count=cJSON_GetArraySize(o->items);
  for(int i=0;i<count;i++){
    const cJSON *v=cJSON_GetArrayItem(o->items,i);
    const char *oldOrigin=cJSON_GetStringValue(get(v,"origin"));
    const char *oldScope=cJSON_GetStringValue(get(v,"remote_scope"));
    if(!oldOrigin||strcmp(oldOrigin,origin)||!oldScope||*oldScope)continue;
    cJSON *copy=cJSON_Duplicate(v,1);if(!copy)continue;
    cJSON_DeleteItemFromObjectCaseSensitive(copy,"remote_scope");
    if(!cJSON_AddStringToObject(copy,"remote_scope",remote_scope)){cJSON_Delete(copy);continue;}
    if(cJSON_ReplaceItemInArray(o->items,i,copy))changed++;else cJSON_Delete(copy);
  }
  return changed;
}
int wetrakr_outbox_ack(WetrakrOutbox *o,const char *key){if(!o||!key||!*key)return 0;int i=0;const cJSON *v;cJSON_ArrayForEach(v,o->items){if(!strcmp(cJSON_GetStringValue(get(v,"key")),key)){cJSON_DeleteItemFromArray(o->items,i);return 1;}i++;}return 0;}
size_t wetrakr_outbox_count(const WetrakrOutbox *o){return o?(size_t)cJSON_GetArraySize(o->items):0;}

static int has_positive(const cJSON *v) {
  if (!v) return 0;
  if (cJSON_IsArray(v) || cJSON_IsObject(v)) {
    const cJSON *child;
    cJSON_ArrayForEach(child, v) if (has_positive(child)) return 1;
    return 0;
  }
  if (cJSON_IsNumber(v)) return v->valuedouble > 0;
  if (cJSON_IsString(v)) return v->valuestring && v->valuestring[0];
  return cJSON_IsTrue(v);
}
cJSON *wetrakr_outbox_build_payload(const cJSON *item, int *is_remove, int *is_delete_play) {
  if (!valid_item(item) || !is_remove || !is_delete_play) return NULL;
  *is_delete_play = 0;
  const char *type = cJSON_GetStringValue(get(item,"type"));
  const char *action = cJSON_GetStringValue(get(item,"action"));
  *is_remove = !strcmp(action,"remove_planning") || !strcmp(action,"remove_dropped");
  *is_delete_play = !strcmp(action,"delete_play");
  if (*is_delete_play) return NULL; /* DELETE /sync/tracklogs/{id} is sent directly, no tracking payload */

  const char *status;
  if (!strcmp(action,"drop")) status = "dropped";
  else if (!strcmp(action,"remove_planning")) status = "planning";
  else if (!strcmp(action,"remove_dropped")) status = "dropped";
  else if (!strcmp(action,"restore_to_planning")) status = "planning";
  else status = "watched"; /* add and unwatch target the watched list */

  cJSON *root = cJSON_CreateObject();
  if (!root) return NULL;

  cJSON *rows = cJSON_CreateArray();
  if (!rows) { cJSON_Delete(root); return NULL; }

  cJSON *target = cJSON_CreateObject();
  if (!target) { cJSON_Delete(root); return NULL; }

  cJSON *ids = cJSON_Duplicate(get(item,"ids"), 1);
  if (!ids || !cJSON_AddItemToObject(target, "ids", ids)) {
    if (ids) cJSON_Delete(ids);
    cJSON_Delete(root);
    return NULL;
  }
  if (!cJSON_AddStringToObject(target, "status", status)) {
    cJSON_Delete(root);
    return NULL;
  }

  cJSON *coordsOwned = NULL;
  if (!strcmp(type, "episode") || !strcmp(type, "episodes")) {
    cJSON *seasons = cJSON_CreateArray();
    if (!seasons) { cJSON_Delete(root); return NULL; }

    const cJSON *coords = get(item, "episodes");
    if (!strcmp(type, "episode")) {
      coordsOwned = cJSON_CreateArray();
      if (!coordsOwned) { cJSON_Delete(root); return NULL; }
      cJSON *coord = cJSON_CreateObject();
      if (!coord) { cJSON_Delete(root); return NULL; }
      if (!cJSON_AddNumberToObject(coord, "season", cJSON_GetNumberValue(get(item, "season"))) ||
          !cJSON_AddNumberToObject(coord, "episode", cJSON_GetNumberValue(get(item, "episode"))) ||
          !cJSON_AddItemToArray(coordsOwned, coord)) {
        cJSON_Delete(root);
        return NULL;
      }
      coords = coordsOwned;
    }

    const cJSON *coord;
    cJSON_ArrayForEach(coord, coords) {
      int sn = (int)cJSON_GetNumberValue(get(coord, "season"));
      int en = (int)cJSON_GetNumberValue(get(coord, "episode"));
      cJSON *seasonNode = NULL;
      const cJSON *existing;
      cJSON_ArrayForEach(existing, seasons)
        if (cJSON_GetNumberValue(get(existing, "number")) == sn) { seasonNode = (cJSON *)existing; break; }
      if (!seasonNode) {
        seasonNode = cJSON_CreateObject();
        cJSON *newEpisodes = cJSON_CreateArray();
        if (!seasonNode || !newEpisodes ||
            !cJSON_AddNumberToObject(seasonNode, "number", sn) ||
            !cJSON_AddItemToObject(seasonNode, "episodes", newEpisodes)) {
          cJSON_Delete(root);
          return NULL;
        }
        if (!cJSON_AddItemToArray(seasons, seasonNode)) {
          cJSON_Delete(root);
          return NULL;
        }
      }
      cJSON *episodeArray = (cJSON *)get(seasonNode, "episodes");
      cJSON *ep = cJSON_CreateObject();
      if (!ep) { cJSON_Delete(root); return NULL; }
      if (!cJSON_AddNumberToObject(ep, "number", en)) { cJSON_Delete(root); return NULL; }
      if (!strcmp(action,"add") && !cJSON_AddStringToObject(ep, "tracked_at", cJSON_GetStringValue(get(item, "tracked_at")))) {
        cJSON_Delete(root);
        return NULL;
      }
      if (!cJSON_AddItemToArray(episodeArray, ep)) { cJSON_Delete(root); return NULL; }
    }

    if (!cJSON_AddItemToObject(target, "seasons", seasons)) { cJSON_Delete(root); return NULL; }
    if (!cJSON_AddItemToArray(rows, target)) { cJSON_Delete(root); return NULL; }
    if (!cJSON_AddItemToObject(root, "shows", rows)) { cJSON_Delete(root); return NULL; }
  } else {
    if (!strcmp(action,"add") && !cJSON_AddStringToObject(target, "tracked_at", cJSON_GetStringValue(get(item, "tracked_at")))) {
      cJSON_Delete(root);
      return NULL;
    }
    if (!cJSON_AddItemToArray(rows, target)) { cJSON_Delete(root); return NULL; }
    if (!cJSON_AddItemToObject(root, !strcmp(type, "show") ? "shows" : "movies", rows)) { cJSON_Delete(root); return NULL; }
  }

  if (!strcmp(action,"add") && !cJSON_AddBoolToObject(root, "allow_rewatch", 1)) {
    cJSON_Delete(root);
    return NULL;
  }

  if (coordsOwned) cJSON_Delete(coordsOwned);
  return root;
}

static int error_strings_match(const cJSON *v, const char *needle, int *seen) {
  if (!v) return 1;
  if (cJSON_IsString(v)) {
    /* An errored row repeats what was sent (ids, status) beside its error text. */
    if (v->string && strcmp(v->string, "error") && strcmp(v->string, "reason") &&
        strcmp(v->string, "message")) return 1;
    if (!v->valuestring || !strcasestr(v->valuestring, needle)) return 0;
    *seen = 1;
    return 1;
  }
  if (cJSON_IsArray(v) || cJSON_IsObject(v)) {
    const cJSON *child;
    cJSON_ArrayForEach(child, v) if (!error_strings_match(child, needle, seen)) return 0;
  }
  return 1;
}
int wetrakr_outbox_response_refused(const cJSON *reply){
  return cJSON_IsObject(reply)&&(has_positive(get(reply,"notFound"))||has_positive(get(reply,"errored")));
}
int wetrakr_outbox_response_confirmed(const cJSON *reply,const char *action){
  if(!cJSON_IsObject(reply)||has_positive(get(reply,"notFound")))return 0;
  /* An add-style operation (add, drop, restore_to_planning) that lands in
   * existing means the title already has that status: a successful no-op. */
  int is_add = !strcmp(action,"add") || !strcmp(action,"drop") || !strcmp(action,"restore_to_planning");
  const cJSON *existing = get(reply,"existing");
  if (is_add && has_positive(existing)) return 1;
  const cJSON *errors=get(reply,"errored");
  if (has_positive(errors)) {
    int seen=0;
    const char *needle;
    if (!strcmp(action,"remove_planning") || !strcmp(action,"remove_dropped") || !strcmp(action,"unwatch"))
      needle = "nothing to remove";
    else if (!strcmp(action,"drop"))
      needle = "Already dropped!";
    else if (!strcmp(action,"restore_to_planning"))
      needle = "Already in planning!";
    else
      needle = "Already added!";
    if (!error_strings_match(errors,needle,&seen) || !seen) return 0;
    return 1; /* the requested end state already exists */
  }
  if (!strcmp(action,"delete_play")) {
    /* DELETE /sync/tracklogs/{id}: success:true means removed; a missing play
     * is not an error because the desired state (play gone) already holds. */
    const cJSON *success=get(reply,"success");
    return cJSON_IsTrue(success);
  }
  if (is_add) return has_positive(get(reply,"added"));
  return has_positive(get(reply,"removed"));
}
