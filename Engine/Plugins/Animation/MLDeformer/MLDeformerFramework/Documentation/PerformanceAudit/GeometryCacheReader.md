# Geometry cache sampling without GeometryCache changes

Verified on November 2, 2026 in CL 58831030, client john.vanderburg_mega_fnmain_mldsandbox, workspace D:/FNMain_MLDSandbox_1. Target: MLDeformerProjectEditor, Win64 Development, engine 6.0.0 CL 59578860.

The MLDeformer reader preserves the sampling optimization without changing GeometryCache. The three GeometryCache files match the depot and were removed from the pending CL and shelf. The new code and tests live in MLDeformerFrameworkEditor.

## Implementation

FMLDeformerGeomCacheReader uses public track, V1 codec, and bulk data APIs. It copies resident compressed bytes while locked, or streams disk data into its own buffer and waits for the request to complete. It then calls the existing V1 DecodeBuffer on the game thread. No reader storage is shared with the renderer, so teardown needs no render flush.

Retained compressed storage is capped at 16 MiB per reader. Larger chunks use temporary storage. Track references are weak, copies own independent scratch storage, and initialization resets storage when training tracks change. Exact track and codec class checks preserve virtual sampling for custom subclasses and other codecs. MLDeformer.UseGeometryCacheReader defaults to true and selects the original virtual sampling path when false.

## Verification

- Final normal editor build succeeded with no compiler warnings or errors. Dependent Neural Morph, Detail Pose, and Nearest Neighbor editor modules were rebuilt.
- Focused MSVC analysis covered the reader, sampler, resident/disk tests, and sampling benchmark. Individual-file compilation exposed missing WeakObjectPtr and Linker includes, which were fixed. The affected files passed the follow-up analysis with no warnings. The sampler and benchmark analyses were also clean.
- MLDeformer.Sampler.GeometryReader.Resident passed. It covers byte-identical decoded meshes, ordered and repeated reads, two tracks, replacement tracks, reset, independent copies, retention bounds, temporary buffers, invalid data, unavailable data, and subclass overrides.
- MLDeformer.Sampler.GeometryReader.OnDisk passed. Saved and reloaded bulk data remains unloaded after reads, and decoded meshes match the original sampling API.
- MLDeformer.Sampler.GeometryReader.SamplingBenchmark passed for Rampage and Cylinder. All inputs and vertex deltas matched the public sampling reference byte for byte for all ten timed passes per asset.
- Final Cylinder run passed all three tests and Gauntlet exited with code 0.
- Epic review checklist, ASCII source, and CRLF source checks completed. No GeometryCache private headers, friend declarations, or build dependency edits were added.

The Rampage editor reported all three tests as successful and saved timings and its automation report, but its forced shutdown was classified by Gauntlet as an unexpected process exit. The final Cylinder run used the supported Automation SoftQuit command and completed normally. An earlier in-place re-encoding fixture was corrected to use public track replacement, since the encoder appends chunks to an existing track.

## Sampling timings

These measure GenerateBasicInputsAndOutputBuffers before training, including sampled buffer file writes. Each asset is duplicated transiently, limited to 1000 frames, sampled once for an untimed reference, then sampled in five alternating reader/control pairs. Output comparisons and CSV writing are outside the timed interval. No training was run and no source assets were saved.

| Asset, final D3D11 run | Frames | Stock GeometryCache median | MLDeformer reader median | Reduction |
| --- | ---: | ---: | ---: | ---: |
| Rampage NMM | 1000 | 6.070667 s | 4.278380 s | 29.5% |
| Cylinder NMM | 1000 | 0.554065 s | 0.381120 s | 31.2% |

Before reverting the GeometryCache edits, a paired D3D12 Rampage baseline measured 4.417105 s for the original CL sampling path with the engine flush fix and 4.235626 s for the new MLDeformer reader. Their ranges overlapped, so the approximately 4% difference is not evidence of a reliable gain over the existing optimized CL. The reader retains that optimization.

A subsequent D3D12 editor startup waited inside nvgpucomp64.dll, before any tests ran. Only this task's editor was stopped, and final verification used D3D11. The user was running automated tests in another editor, which was left untouched. These are warm sampling measurements under a concurrent workload. They do not establish cold physical disk performance or a precise comparison between the D3D12 baseline and the final D3D11 sessions.

| Run | Five measured passes, seconds |
| --- | --- |
| Rampage, engine fix, D3D12 | 4.561644, 4.338599, 4.417105, 5.127416, 4.403514 |
| Rampage, MLDeformer reader, D3D12 | 4.288863, 4.176890, 4.140112, 4.235626, 4.427946 |
| Rampage, stock GeometryCache, D3D11 | 6.178697, 6.070667, 5.960500, 5.987545, 6.155385 |
| Rampage, MLDeformer reader, D3D11 | 4.329215, 4.278380, 4.426083, 4.220706, 4.239833 |
| Cylinder, stock GeometryCache, D3D11 | 0.553644, 0.592882, 0.552728, 0.554065, 0.555898 |
| Cylinder, MLDeformer reader, D3D11 | 0.381120, 0.380585, 0.382572, 0.383412, 0.380388 |

## Evidence and reproduction

Project: D:/FNMain_MLDSandbox_1/Sandbox/Anim/MLDeformerExample/MLDeformerProject.uproject.

Run the ue-build-tools RunUAT wrapper with RunUnreal, -test=UE.EditorAutomation, -Build=editor, -RunTest="MLDeformer.Sampler.GeometryReader;SoftQuit", -unattended, and -MaxDuration=600. Use a distinct -ReportExportPath and pass these EditorArgs:

```text
-MLDeformerSamplingAsset=/Game/Cylinder/Rig/MLD_Cylinder_NMM.MLD_Cylinder_NMM
-MLDeformerSamplingVariant=plugin_only_cylinder_d3d11
-MLDeformerSamplingOutputDir=D:/FNMain_MLDSandbox_1/Sandbox/Anim/MLDeformerExample/Saved/MLDeformerSampling/plugin_only_cylinder_d3d11
-ModelContextProtocolPort=8002 -d3d11 -nosplash -NoSound
```

For Rampage, use /Game/Rampage/Rig/MLD_Rampage_NMM.MLD_Rampage_NMM and a distinct output directory. Quote each PowerShell argument as one argument. The explicit output directory preserves CSV and buffers beyond Gauntlet temporary-directory cleanup.

Artifacts remain under D:/FNMain_MLDSandbox_1/Sandbox/Anim/MLDeformerExample/Saved/MLDeformerSampling:

- engine_fix_baseline/Report/index.json contains the initial D3D12 baseline and its ten timings. Its temporary binary buffers and CSV were cleaned by Gauntlet.
- plugin_only_rampage_d3d11 contains timings.csv, inputs.bin, outputs.bin, and Report/index.json.
- plugin_only_cylinder_d3d11 contains timings.csv, inputs.bin, outputs.bin, and Report/index.json.

| Saved output | SHA256 |
| --- | --- |
| Rampage inputs | A01FB9325A4F95BFE8EC916F2AF62D836FC926A93064BF19D3D9D4EA602AA43E |
| Rampage deltas | 0F09AEC6A2C2D844EBACCC6D861D4885762B2A99AB00C28F43406A0F9CB51EDC |
| Cylinder inputs | 21F9630021E72B08CA14A9E188060EDDEDDB211ACDC0A9F08DFD953020CAA7D8 |
| Cylinder deltas | F7D65DB6065556AFBD095AD4A39722A71EEABC07AE8AB3EC37DBC4FD8C1C8192 |

Logs are in C:/Users/john.vanderburg/AppData/Local/Temp:

- ubt-1793617070.log: initial baseline, exit 0.
- ubt-1793618470.log: successful Rampage automation cases and timings, unexpected forced shutdown in Gauntlet.
- ubt-1793618765.log: initial analysis with two include failures, clean sampler and benchmark analysis.
- ubt-1793618890.log: reader and test follow-up analysis, exit 0.
- ubt-1793618944.log: final normal editor build, exit 0.
- ubt-1793619009.log: final Cylinder automation and Gauntlet, exit 0.

UBA executed the compilation actions. A resolved Horde cluster was not confirmed in these logs. If distributed workers are needed, check the Horde Compute access profile in SailPoint.
