/* The part of the torrent engine's interface that tools/engine/sbengine.cpp uses, for a test without the engine. */
#ifndef NUVIO_ENGINE_FAKE_H
#define NUVIO_ENGINE_FAKE_H
#include <cstddef>
#include <cstdint>

typedef std::uint32_t nuvio_engine_status;
enum { NUVIO_ENGINE_STATUS_OK = 0, NUVIO_ENGINE_STATUS_EMPTY = 1 };
enum { NUVIO_ENGINE_UPLOAD_LIMITED = 1, NUVIO_ENGINE_TORRENT_PROFILE_SOFT = 1, NUVIO_ENGINE_TORRENT_SOURCE_MAGNET = 0 };
enum {
  NUVIO_ENGINE_EVENT_TORRENT_ADDED = 1,
  NUVIO_ENGINE_EVENT_TORRENT_METADATA_READY,
  NUVIO_ENGINE_EVENT_TORRENT_ERROR,
  NUVIO_ENGINE_EVENT_STREAM_PREPARED,
  NUVIO_ENGINE_EVENT_TORRENT_REMOVED,
  NUVIO_ENGINE_EVENT_STREAM_STOPPED,
  NUVIO_ENGINE_EVENT_DISK_CACHE_RECLAIMED
};
struct nuvio_engine;
struct nuvio_engine_config {
  const char *data_directory, *cache_directory;
  std::uint64_t memory_cache_capacity_bytes, disk_cache_capacity_bytes, streaming_window_bytes, streaming_segment_bytes;
  int upload_mode, torrent_profile;
  std::uint64_t upload_limit_bytes_per_second;
  std::uint32_t stream_inactivity_timeout_milliseconds, warm_torrent_timeout_milliseconds;
};
struct nuvio_engine_torrent_request {
  const char *magnet_uri;
  int source_type;
};
struct nuvio_engine_event {
  std::uint32_t type;
  std::uint64_t request_id;
  char torrent_id[65], message[256], stream_id[65], stream_url[512];
};
struct nuvio_engine_stream_request {
  const char *torrent_id;
  std::uint32_t file_index;
};
struct nuvio_engine_file {
  std::uint64_t size;
  char path[1024];
};
struct nuvio_engine_stats {
  std::uint32_t connected_peers, connected_seeds, known_peers, connecting_peers;
  std::uint64_t download_rate_bytes_per_second, upload_rate_bytes_per_second, total_payload_download_bytes;
  std::uint64_t disk_cache_used_bytes, disk_cache_capacity_bytes, window_capacity_bytes, window_resident_bytes;
  std::uint64_t window_freed_bytes, window_refetched_pieces, memory_cache_used_bytes;
  std::uint8_t window_unsupported;
};
#define nuvio_engine_config_init(p) (*(p) = {})
#define nuvio_engine_torrent_request_init(p) (*(p) = {})
#define nuvio_engine_event_init(p) (*(p) = {})
#define nuvio_engine_stream_request_init(p) (*(p) = {})
#define nuvio_engine_file_init(p) (*(p) = {})
#define nuvio_engine_stats_init(p) (*(p) = {})

const char *nuvio_engine_version_string();
const char *nuvio_engine_protocol_backend_version();
const char *nuvio_engine_status_message(nuvio_engine_status);
nuvio_engine_status nuvio_engine_create(const nuvio_engine_config *, nuvio_engine **);
void nuvio_engine_destroy(nuvio_engine *);
nuvio_engine_status nuvio_engine_add_torrent(nuvio_engine *, const nuvio_engine_torrent_request *, std::uint64_t *);
nuvio_engine_status nuvio_engine_remove_torrent(nuvio_engine *, const char *, std::uint64_t *);
nuvio_engine_status nuvio_engine_prepare_stream(nuvio_engine *, const nuvio_engine_stream_request *, std::uint64_t *);
nuvio_engine_status nuvio_engine_poll_event(nuvio_engine *, nuvio_engine_event *);
nuvio_engine_status nuvio_engine_get_file_count(nuvio_engine *, const char *, std::size_t *);
nuvio_engine_status nuvio_engine_get_file(nuvio_engine *, const char *, std::size_t, nuvio_engine_file *);
nuvio_engine_status nuvio_engine_get_stats(nuvio_engine *, nuvio_engine_stats *);
nuvio_engine_status nuvio_engine_set_streaming_window(nuvio_engine *, std::uint64_t);
nuvio_engine_status nuvio_engine_relocate(nuvio_engine *, const char *, std::uint64_t);
nuvio_engine_status nuvio_engine_apply_setting(nuvio_engine *, const char *, int);
nuvio_engine_status nuvio_engine_set_rate_limits(nuvio_engine *, std::uint64_t, std::uint64_t);
#endif
