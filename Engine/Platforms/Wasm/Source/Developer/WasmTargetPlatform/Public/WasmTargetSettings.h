// Copyright Epic Games, Inc. All Rights Reserved.
// UE59 WEB-21, POL-48: the Wasm project settings (Project Settings > Platforms > Wasm). One section for every web option
// (PLAN.md 2.10): [/Script/WasmTargetPlatform.WasmTargetSettings] in the project's DefaultEngine.ini. UBT, UAT, the cooker
// and the page read the keys from config, so nothing at run time loads this class. UAT writes the page fields into the staged
// index.html's <meta> tags (Engine/Platforms/Wasm/Docs/PageContract.md lists them); the defaults here are the template's.

#pragma once

#include "CoreMinimal.h"
#include "UObject/Object.h"
#include "UObject/SoftObjectPath.h"
#include "WasmTargetSettings.generated.h"

UENUM(BlueprintType)
enum class EWasmStartMode : uint8
{
	/** The cover lifts as soon as the game is ready (sound starts on the first click or key) */
	Auto,
	/** The cover waits for a click once the game is ready (that click starts sound and takes the pointer) */
	Click,
};

UENUM(BlueprintType)
enum class EWasmMobilePolicy : uint8
{
	/** Phones and tablets get a warning, the game still loads */
	Warn,
	/** Phones and tablets get a message instead of the game (nothing is downloaded) */
	Block,
	/** No message for phones and tablets */
	Allow,
};

UENUM(BlueprintType)
enum class EWasmPersistentStorage : uint8
{
	/** Ask the browser to keep the game's files at page load */
	Load,
	/** Ask once the game is ready (some browsers show a prompt) */
	Ready,
	/** Never ask */
	Never,
};

/** Review P3: what a link's ?args= may pass to the engine (the arguments go first on the command line) */
UENUM(BlueprintType)
enum class EWasmQueryArgs : uint8
{
	/** By configuration: All in Debug and Development, Safe in Test and Shipping */
	Default,
	/** Every argument (a shared link can pass -ExecCmds, -ini: overrides, another map) */
	All,
	/** Only the page's allow-list (a map under /Game/, -culture=, -WebQualityPreset=, -WebScreenPercentage=, -tier switches);
	 *  the rest are dropped with a PAGE ARGS line */
	Safe,
	/** None */
	Off,
};

UCLASS(config = Engine, defaultconfig, BlueprintType)
class WASMTARGETPLATFORM_API UWasmTargetSettings : public UObject
{
	GENERATED_BODY()

public:
	/** Writes these settings to the project's Config/DefaultEngine.ini (for scripts and agents: Python, MCP; the editor's
	 *  Project Settings page saves on its own). True when the file was written */
	UFUNCTION(BlueprintCallable, Category = "Wasm")
	bool SaveToProjectConfig()
	{
		return TryUpdateDefaultConfigFile();
	}

	// ---- Page ---------------------------------------------------------------------------------------------------------

	/** The page title and the cover's heading; empty: the project name */
	UPROPERTY(EditAnywhere, config, Category = "Page")
	FString PageTitle;

	/** When the loading cover lifts */
	UPROPERTY(EditAnywhere, config, Category = "Page")
	EWasmStartMode StartMode = EWasmStartMode::Auto;

	/** Device pixels per CSS pixel for the render target (1: the canvas renders at CSS resolution) */
	UPROPERTY(EditAnywhere, config, Category = "Page", meta = (ClampMin = "0.5", ClampMax = "4"))
	float MaxDevicePixelRatio = 1.0f;

	/** UE command-line switches every load gets (after the page's ?args=). The default keeps the task graph inside Chrome's
	 *  Worker limit */
	UPROPERTY(EditAnywhere, config, Category = "Page")
	FString PageArgs = TEXT("-TaskGraphUseDynamicThreadCreation=1 -oversubscriptionratio=1");

	/** What a link's ?args= may pass (meta ue-query-args). Default: everything in Development, an allow-list in Test and
	 *  Shipping */
	UPROPERTY(EditAnywhere, config, Category = "Page")
	EWasmQueryArgs QueryArgs = EWasmQueryArgs::Default;

	/** Extra switches for Firefox only (for example a cheaper auto exposure, where pipelines compile one at a time) */
	UPROPERTY(EditAnywhere, config, Category = "Page")
	FString FirefoxArgs;

	/** The key hint shown while playing, as Key=Text pairs: "Esc=Menu;Tab=Controls". Empty: no hint */
	UPROPERTY(EditAnywhere, config, Category = "Page")
	FString KeyHint;

	/** An https link the end card offers when the game ends, and its text */
	UPROPERTY(EditAnywhere, config, Category = "Page")
	FString EndLinkUrl;

	UPROPERTY(EditAnywhere, config, Category = "Page")
	FString EndLinkText;

	/** An intro shell (POL-5): the page path of a script the project stages through Build/Wasm/Template (for example
	 *  "shell/intro.js"); it registers with ue.shell and plays while the engine boots. Empty: none */
	UPROPERTY(EditAnywhere, config, Category = "Page")
	FString IntroShellScript;

	// ---- Branding (POL-4) ------------------------------------------------------------------------------------------------

	/** The accent colour (#rrggbb): browser theme colour, loading bar and key caps. Empty: the template's */
	UPROPERTY(EditAnywhere, config, Category = "Branding")
	FString ThemeColor;

	/** The loading cover's background colour (#rrggbb). Empty: the template's dark gradient */
	UPROPERTY(EditAnywhere, config, Category = "Branding")
	FString CoverBackgroundColor;

	/** An image shown on the loading cover (png, jpg or webp), staged as splash.<ext> */
	UPROPERTY(EditAnywhere, config, Category = "Branding", meta = (FilePathFilter = "Image files (*.png;*.jpg;*.webp)|*.png;*.jpg;*.jpeg;*.webp", RelativeToGameDir))
	FFilePath SplashImage;

	/** The page icon (png or ico), staged as favicon.<ext>. Empty: none (no favicon request either) */
	UPROPERTY(EditAnywhere, config, Category = "Branding", meta = (FilePathFilter = "Icons (*.png;*.ico)|*.png;*.ico", RelativeToGameDir))
	FFilePath FaviconFile;

	// ---- Compatibility ------------------------------------------------------------------------------------------------

	/** Below this many logical CPUs the player gets a warning */
	UPROPERTY(EditAnywhere, config, Category = "Compatibility", meta = (ClampMin = "0"))
	int32 MinLogicalCpus = 4;

	/** Below this much device memory (GB, as the browser reports it) the player gets a warning */
	UPROPERTY(EditAnywhere, config, Category = "Compatibility", meta = (ClampMin = "0"))
	int32 MinDeviceMemoryGB = 8;

	/** WebGPU features the cooked textures need, comma separated; a GPU without them gets a message */
	UPROPERTY(EditAnywhere, config, Category = "Compatibility")
	FString RequiredTextureFeatures = TEXT("texture-compression-bc");

	/** Phones and tablets */
	UPROPERTY(EditAnywhere, config, Category = "Compatibility")
	EWasmMobilePolicy MobileDevices = EWasmMobilePolicy::Warn;

	/** The line browsers other than Chrome read; empty: the built-in line; "none": no line */
	UPROPERTY(EditAnywhere, config, Category = "Compatibility")
	FString OtherBrowserAdvice;

	/** A link offered to players whose browser cannot run the game (a native build, a store page) */
	UPROPERTY(EditAnywhere, config, Category = "Compatibility")
	FString NativeBuildUrl;

	/** The first-visit GPU timing check picks a starting resolution (its budget is a placeholder: measure before enabling) */
	UPROPERTY(EditAnywhere, config, Category = "Compatibility")
	bool bGpuCheckPicksResolution = false;

	// ---- Error reports (POL-40) ---------------------------------------------------------------------------------------

	/** An https endpoint that takes a JSON POST when the game stops with an error (kind, message, last engine lines, browser
	 *  and GPU; no query string, no cookies). Empty: no reports */
	UPROPERTY(EditAnywhere, config, Category = "Error reports")
	FString CrashReportUrl;

	/** True: the error card offers "Send a report" and nothing leaves before the click. False: the report goes at once */
	UPROPERTY(EditAnywhere, config, Category = "Error reports")
	bool bCrashReportAsksFirst = true;

	// ---- Renderer -----------------------------------------------------------------------------------------------------

	/** Cook the desktop renderer tier (SP_WEBGPU_SM5) beside the mobile tier; the page picks one per GPU (REN-3) */
	UPROPERTY(EditAnywhere, config, Category = "Renderer")
	bool bTargetDesktopTier = false;

	// ---- Data cache and packaging -------------------------------------------------------------------------------------

	/** For hosts that cannot send the isolation headers (COOP/COEP; a plain static host): the service worker adds them and
	 *  the page reloads once under it. Off for hosts that send them (templates/ in Build/Tools/deploy) */
	UPROPERTY(EditAnywhere, config, Category = "Data cache")
	bool bInjectIsolationHeaders = false;

	/** When the page asks the browser to keep the game's files */
	UPROPERTY(EditAnywhere, config, Category = "Data cache")
	EWasmPersistentStorage PersistentStorage = EWasmPersistentStorage::Load;

	/** Brotli quality of the staged files for Test and Shipping (11: smallest download, slowest packaging) */
	UPROPERTY(EditAnywhere, config, Category = "Packaging", meta = (ClampMin = "1", ClampMax = "11"))
	int32 BrotliQualityRelease = 11;

	/** Brotli quality for Development and Debug stages (fast restage) */
	UPROPERTY(EditAnywhere, config, Category = "Packaging", meta = (ClampMin = "1", ClampMax = "11"))
	int32 BrotliQualityDevelopment = 5;

	/** Compress the pak and IoStore containers with the packaging settings' format (Oodle Kraken). On (Q-67 with WEB-12): with
	 *  Oodle in wasm, Kraken containers start as soon as or sooner than raw ones with Brotli siblings and halve the browser
	 *  cache. Off stages them uncompressed */
	UPROPERTY(EditAnywhere, config, Category = "Packaging")
	bool bCompressContainers = true;

	/** The folder, relative to the project, of the shader hot lists: ShaderHotList-<format>-<platform>.txt, one 16-digit hex
	 *  shader hash per line (the shaders the game's pipelines use). For each list, IoStore groups that format's library shaders
	 *  listed apart from unlisted, so start-up reads touch only the listed groups. Empty: Build/Wasm/ShaderHotLists. No list:
	 *  the engine's grouping */
	UPROPERTY(EditAnywhere, config, Category = "Packaging")
	FString ShaderHotListDirectory;

	/** Where the code of a format's never-listed shader groups goes, as <format>-<platform>:<container> (for example
	 *  SF_WEBGPU_ES3_1-SP_WEBGPU_ES3_1:pakchunk5): a container of the project's chunk layout that the page loads after start-up.
	 *  Only a format with a hot list; without an entry the groups stay in their library's container */
	UPROPERTY(EditAnywhere, config, Category = "Packaging")
	TArray<FString> ShaderColdContainers;
};
