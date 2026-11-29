/* The backends compiled in: each DM_HAVE_* comes from the build. */
#include <stddef.h>

#include "dm.h"

extern const dm_backend dm_backend_e200, dm_backend_double, dm_backend_decnumber, dm_backend_mpdec,
    dm_backend_mapm, dm_backend_intel_64, dm_backend_intel_128;

const dm_backend *const dm_backends[] = {
#ifdef DM_HAVE_E200
    &dm_backend_e200,
#endif
#ifdef DM_HAVE_DOUBLE
    &dm_backend_double,
#endif
#ifdef DM_HAVE_DECNUMBER
    &dm_backend_decnumber,
#endif
#ifdef DM_HAVE_INTEL
    &dm_backend_intel_64,
    &dm_backend_intel_128,
#endif
#ifdef DM_HAVE_MPDEC
    &dm_backend_mpdec,
#endif
#ifdef DM_HAVE_MAPM
    &dm_backend_mapm,
#endif
    NULL,
};
