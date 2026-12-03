#ifndef NGBA_AUDIO_STREAM_PROBE_UI_H
#define NGBA_AUDIO_STREAM_PROBE_UI_H

#include <e32std.h>
#include <absl/base/nullability.h>

namespace classic_demo_ui {
using FeatureAction = TInt (*absl_nonnull)(void* absl_nullable context);
TInt Show(const TDesC& title, const TDesC& action, const TDesC& evidence,
          const TDesC& result_caption, FeatureAction feature,
          void* absl_nullable context);
}
#endif
