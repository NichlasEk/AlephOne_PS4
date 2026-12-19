#ifndef ALEPHONE_PS4_CONFIG_H
#define ALEPHONE_PS4_CONFIG_H

/* Package metadata */
#define PACKAGE "AlephOne"
#define PACKAGE_BUGREPORT "https://github.com/Aleph-One-Marathon/alephone/issues"
#define PACKAGE_NAME "Aleph One"
#define PACKAGE_STRING "Aleph One 20261114"
#define PACKAGE_TARNAME "AlephOne"
#define PACKAGE_URL "https://alephone.lhowon.org/"
#define PACKAGE_VERSION "20261114"
#define VERSION "20261114"
#define TARGET_PLATFORM "orbis x86_64"
#define PKGDATADIR "/app0/data"

/* Required headers/functions available on OpenOrbis */
#define HAVE_UNISTD_H 1
#define HAVE_SNPRINTF 1
#define HAVE_VSNPRINTF 1

/* SDL2 & PacBrew libraries */
#define HAVE_SDL 1
#define HAVE_SDL_TTF 1
#define HAVE_SDL_IMAGE 1
#define HAVE_ZLIB 1
#define HAVE_PNG 1
#define HAVE_SNDFILE 1

/* OpenAL enabled (linked against PS4 OpenAL Soft static lib) */
#define HAVE_OPENAL 1

/* Disable desktop-only / unavailable features */
#define DISABLE_NETWORKING 1
/* #undef HAVE_OPENGL */
/* #undef HAVE_CURL */
/* #undef HAVE_ZZIP */
/* #undef HAVE_MINIUPNPC */
/* #undef HAVE_NFD */
/* #undef HAVE_STEAM */
/* #undef FILM_EXPORT */

#endif /* ALEPHONE_PS4_CONFIG_H */
