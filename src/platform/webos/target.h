/* What the webOS package has and how it behaves. The shared code reads these instead of asking which OS it is on;
   tools/build.sh includes this file in every source file. */
#ifndef SB_TARGET_H
#define SB_TARGET_H
#define SB_PKG_KIND "_arm.ipk"
#define SB_MIGRATE_WEBOS 1 /* first run: import the old app id's data (core/migrate.c) */
#define SB_DL_SUFFIX ".so"
#define SB_HAS_USB 1 /* an optional USB drive for the P2P cache */
#define SB_HAS_CAST 1 /* the cast receiver */
#define SB_HAS_DTS 1 /* DTS and TrueHD converted on the device (libsbdts) */
#define SB_GL_ES 1
#define SB_POINTER 1 /* the Magic Remote's pointer: rows hold still under it (board.c) */
#define SB_TV_PACER 1 /* the loop paces itself and finds the panel's refresh rate */
#define SB_WEBOS 1
#define SB_SYS_JPEG 1 /* the TV has libjpeg.so.62 (libjpeg-turbo): JPEGs decoded scaled (ui/jpegscale.c) */
#define SB_IMG_BUDGET_MB 40 /* the TVs have little memory to spare */
#define SB_TEX_COMPRESS 1 /* pictures kept as ETC1/ETC2 textures where the GPU takes them (ui/etc.c) */
#define SB_VTX_CLIENT_ARRAYS 1 /* the driver maps new memory for every buffer update */
#define SB_SDL_QUEUE_BY_NAME 1 /* older TVs have an SDL without the audio queue */
#define SB_720_FULLSCREEN 1 /* 720p drawing goes to a fullscreen window, which the TV scales */
#endif
