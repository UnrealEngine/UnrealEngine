// Copyright Epic Games, Inc. All Rights Reserved.


Summary
- This automation cycles editor viewport platform previews, starts a PIE session for each preview, captures a high resolution screenshot, waits for completion, ends PIE, and finally disables the preview
- The per-preview behavior is implemented by the latent command "FApplyPreview"

What the automation does
- Enumerates preview platforms available in the editor
- For each supported preview:
  - Applies the preview changing it into the Viewport
  - Starts a PIE session
  - Requests a screenshot using "UAutomationBlueprintFunctionLibrary::TakeHighResScreenshot"
  - Waits for the "UAutomationEditorTask" to finish the screenshot compare, then requests end play and finish the PIE

Minimum requirements to move to another project
- Project must be built as an Editor target (the code is editor-only)
- Include the test in a module that is linked with editor and automation modules, right now works with tags: [Rendering][Viewport][PIE]
- Editor/test modules must be present in Build.cs so the code can compile and run
  - Ensure the PrivateDependencyModuleNames has the next modules in the Target.bBuildEditor (if not can cause compile errors on Horde)
    "EditorScriptingUtilities",
    "UnrealEd"
  - Also for the Target.bCompileAgainstEditor could ask for module (if there are errors compiling)
    "LevelEditor"
- Runtime preconditions:
  - Engine/editor must be able to start PIE sessions on the host machine
  - The preview shader platforms you want to test must have compiled support (the code checks this via "FDataDrivenPlatformInfoRegistry::HasCompiledSupportForPlatform")
  - Screenshots are written to "FPaths::ScreenShotDir()" or "Saved/Automation"; ensure file I/O permissions are available.
  - Be sure to add Screenshot Ground Truth in the Screenshot Comparison inside the Session Frontend

- Running:
  - Open the Editor's Session Frontend and select the Automation tab, you can filter using one of the tags or search in Editor->Viewport->PreviewInEditor

Notes & tips for rendering test projects
- Screenshot resolution and naming:
  - The code uses "TakeHighResScreenshot(3000, 2000, BaseName)". Size can be adjusted and name can be changed, right now it assigns the name of the shader platform
  - Screenshots are looked for in "FPaths::ScreenShotDir()" and then "Saved/" if not found; ensure your pipeline picks up saved images from those locations

## Installing this plugin into another project

Follow these steps to include and build the complete `PreviewInEditor` plugin in another Unreal project (Editor build required):

1. Copy the plugin folder
   - Copy the entire plugin directory `Plugins/Tests/PreviewInEditor` into your project at `Project/Plugins/PreviewInEditor`. Preserve the directory structure and include the `.uplugin` and `Source` folders.

2. Verify the `.uplugin` module type
   - Ensure `PreviewInEditor.uplugin` contains a module entry with `"Type": "Editor"`. This plugin is Editor-only and will not compile for non-editor targets.

3. Required module dependencies
   - The plugin depends on editor and automation modules. Confirm the plugin `Build.cs` lists these modules in `PrivateDependencyModuleNames` inside the `if (Target.bBuildEditor)` block:
     - `UnrealEd`
     - `LevelEditor`
     - `AutomationController`
     - `EditorScriptingUtilities`
     - `RHI`
     - `FunctionalTesting`
   - If your project or engine build differs, add any missing modules used by the plugin to the list before building.

4. Regenerate project files
   - From the project root run: right‑click your `.uproject` and choose `Generate Visual Studio project files`, or run the engine's `GenerateProjectFiles` script.

5. Build the editor target
   - Open the generated solution in Visual Studio and build the Editor target (e.g., `ProjectEditor` or `UE5Editor`). The plugin compiles only for editor builds.
   - If you use the source-built engine, ensure your Engine target is rebuilt if necessary.

6. Run and validate
   - Open the Session Frontend -> Automation tab and filter by tags like `[Rendering][Viewport][PIE]` or search for `Editor.Viewport.ChangeShaderPlatformsInViewport`.
   - Run the tests to confirm screenshots and PIE flows operate as expected.

8. Notes and troubleshooting
   - The plugin requires an editor-capable build on the host machine (PIE support, file I/O for screenshots).
   - If you encounter unresolved externals at link time, inspect the plugin `Build.cs` and add the module that owns the symbol to `PrivateDependencyModuleNames` in the `if (Target.bBuildEditor)` block, then regenerate project files and rebuild.
   - For CI/Horde: ensure the build environment provides editor modules (Editor targets) and permissions to write `Saved/Automation` or screenshot directories.

9. Optional: make plugin installable
   - To ship the plugin with the project and allow users to enable it without copying files, set `EnabledByDefault` in the `.uplugin` or include the plugin in your project's `Plugins` folder before generating project files.

## Adding Ground Truths (per-platform screenshots)

The automation captures a high-resolution screenshot per preview and compares results using the Editor's Screenshot Comparison tooling. Add per-platform ground truths so automated runs can validate rendering output.

1. Generate baseline screenshots locally
   - Run the automation locally using the `PIE` subtest for `Editor.Viewport.ChangeShaderPlatformsInViewport`. This will run PIE for each preview and request a high-res screenshot.
   - Screenshots are written to the engine/project screenshot folders (typically `FPaths::ScreenShotDir()` or `Saved/Automation` / `Saved/Screenshots`). Locate the produced files after the test finishes.

2. Naming and matching
   - The test calls `TakeHighResScreenshot(Width, Height, PreviewName.ToString())` and uses `PreviewName` as the screenshot base name. Use that exact name when registering ground truths so the comparison finds the correct baseline for each preview.
   - Note: The UI dropdown displayed in the editor may strip the `SP_` or `_Preview` parts; the actual screenshot base name is the `FName` passed into `TakeHighResScreenshot` (see the logs produced by the test for the exact base names used).

3. Register ground truths in the Editor (Session Frontend)
   - Open the Editor and go to Window -> Developer Tools -> Session Frontend.
   - Select the `Automation` tab and open the `Screenshot Comparison` view.
   - Use `Add Ground Truth` (or `Import Baseline`) and point it at the screenshot file you generated for that preview.
   - When prompted, set:
     - Test name: `Editor.Viewport.ChangeShaderPlatformsInViewport` (and the `PIE` subtest if requested).
     - Platform/Preview name: the exact `PreviewName` used by the screenshot (match the base name).
     - Resolution and any flags to match the captured screenshot.
   - Save the ground truth entry. Repeat for each preview platform.

4. Store baselines in source control (recommended)
   - Do not rely on `Saved/` being present on build machines or CI. Copy the finalized ground-truth PNGs into a tracked folder in your project, e.g. `Project/Content/Automation/GroundTruth/PreviewInEditor/<PreviewName>/`.
   - When you `Add Ground Truth` in the Session Frontend, point to the files stored under that tracked folder so they become part of the repo and accessible to all developers and CI agents.

5. CI / Horde considerations
   - Ensure the CI environment has access to the committed ground-truth images or a known shared artifact store.
   - Configure your automation runner to locate the reference images in the same path you recorded them from, or copy them to the automation reference path before running comparisons.
   - Ensure the build agents can start PIE and have permissions to write screenshots to the configured temp/output directories.

6. Troubleshooting
   - If comparisons fail due to name mismatches, re-run the test locally and inspect the log lines `SetEditorSimulatedPlatformPreview: Preview option <Name> ...` and the `TakeHighResScreenshot` call to confirm the exact base name used.
   - If screenshots are missing or blank, verify the PIE runs completed and the `UAutomationEditorTask` completed successfully.
