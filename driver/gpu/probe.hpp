#pragma once

namespace gpu {
// A host that launches the renderer in a native child can retry with POCKETNT_GPU_OLD.
constexpr int kProbeTryOlder = 2;
}
