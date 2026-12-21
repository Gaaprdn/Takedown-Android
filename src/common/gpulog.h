#pragma once
// .devbug28: GENERAL > GPU LOG (Options::gpu_log, default mati), terpisah dari HUD LOG.
// File PrdnID/Burnout3/logs/gpu_diag.log, dibuat ulang tiap game dibuka, maksimal 4 MB.

namespace gpulog {

bool On();
void Line(const char* fmt, ...) __attribute__((format(printf, 1, 2)));

}  // namespace gpulog
