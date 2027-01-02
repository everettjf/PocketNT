# Direct3D 12 test component

The opt-in renderer builds vkd3d-proton and dxil-spirv from the revisions in
`sources.json`. The staged notices include the LGPL 2.1 license, copyright
notices, and licenses for dxil-spirv, SPIRV-Headers, Vulkan-Headers,
SPIRV-Cross and SPIRV-Tools. `profile.json` identifies the patches and build.

The ARM64 and x64 Windows test DLLs use the vkd3d-proton root-signature
codec. The matching source, patches, build scripts and relink materials
must accompany distribution of the optional binaries under the applicable
licenses. The normal HarmonyOS app build leaves this component out.
