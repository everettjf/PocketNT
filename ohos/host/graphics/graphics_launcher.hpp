#pragma once

enum GraphicsRequest {
    RunProbe = 1, CloseProbe, RunRenderer, RunCompatibleRenderer, RunRendererInfo, RunVulkan, RunOlderProbe,
    RunRendererWithoutTranscode, RunZink,
};
enum GraphicsSupport { SoftwareOnly = 0, Direct3D, Direct3DOlder, TryOlderRenderer };
inline constexpr char kPhoneGraphicsEntry[] = "libpnt_ohos_child.so:PntOhosPhoneGraphics";

// Owns the application end of the session's private renderer socket.
void serve_graphics_launcher(int socket, GraphicsRequest direct3d);
