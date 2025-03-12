// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreTypes.h"
#include "ColorManagement/ColorSpace.h"
#include "Engine/EngineTypes.h"
#include "Engine/TextureDefines.h"
#include "Containers/UnrealString.h"
#include "Misc/FrameRate.h"
#include "Misc/Timecode.h"
#include "UObject/ObjectMacros.h"
#include "UObject/ScriptMacros.h"
#include "BaseMediaSource.h"

#include "ImgMediaSource.generated.h"

class AActor;
class FImgMediaMipMapInfo;

/** This provides customized editing of SequencePath. */
USTRUCT()
struct IMGMEDIA_API FImgMediaSourceCustomizationSequenceProxy
{
	GENERATED_BODY()
};

// TODO: EMediaSourceEncoding, FMediaSourceColorSettings & FNativeMediaSourceColorSettings should be moved up to BaseMediaSource.h and unified with UCaptureCardMediaSource settings.

/** List of source encodings that can be converted to linear. (Integer values match the ETextureSourceEncoding values in TextureDefines.h */
UENUM()
enum class EMediaSourceEncoding : uint8
{
	MSE_None	= 0 UMETA(DisplayName = "None", ToolTip = "The source encoding is not overridden."),
	MSE_Linear	= 1 UMETA(DisplayName = "Linear", ToolTip = "The source encoding is considered linear."),
	MSE_sRGB	= 2 UMETA(DisplayName = "sRGB", ToolTip = "sRGB source encoding to be linearized"),
	MSE_ST2084	= 3 UMETA(DisplayName = "ST 2084/PQ", ToolTip = "SMPTE ST 2084/PQ source encoding to be linearized"),
	MSE_SLog3	= 12 UMETA(DisplayName = "SLog3", ToolTip = "Sony SLog3 source encoding to be linearized"),

	MSE_MAX,
};

/* Manual definition of media source color space & encoding. */
USTRUCT(BlueprintType)
struct FMediaSourceColorSettings
{
	GENERATED_USTRUCT_BODY()

	FMediaSourceColorSettings()
		: EncodingOverride(EMediaSourceEncoding::MSE_None)
		, ColorSpaceOverride(ETextureColorSpace::TCS_None)
		, RedChromaticityCoordinate(FVector2D::ZeroVector)
		, GreenChromaticityCoordinate(FVector2D::ZeroVector)
		, BlueChromaticityCoordinate(FVector2D::ZeroVector)
		, WhiteChromaticityCoordinate(FVector2D::ZeroVector)
		, ChromaticAdaptationMethod(ETextureChromaticAdaptationMethod::TCAM_Bradford)
	{}

	/** Source encoding of the media. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = ColorManagement)
	EMediaSourceEncoding EncodingOverride;

	/** Source color space of the media. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = ColorManagement)
	ETextureColorSpace ColorSpaceOverride;

	/** Red chromaticity coordinate of the source color space. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = ColorManagement, meta = (EditCondition = "ColorSpaceOverride == ETextureColorSpace::TCS_Custom"))
	FVector2D RedChromaticityCoordinate;

	/** Green chromaticity coordinate of the source color space. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = ColorManagement, meta = (EditCondition = "ColorSpaceOverride == ETextureColorSpace::TCS_Custom"))
	FVector2D GreenChromaticityCoordinate;

	/** Blue chromaticity coordinate of the source color space. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = ColorManagement, meta = (EditCondition = "ColorSpaceOverride == ETextureColorSpace::TCS_Custom"))
	FVector2D BlueChromaticityCoordinate;

	/** White chromaticity coordinate of the source color space. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = ColorManagement, meta = (EditCondition = "ColorSpaceOverride == ETextureColorSpace::TCS_Custom"))
	FVector2D WhiteChromaticityCoordinate;

	/** Chromatic adaption method applied if the source white point differs from the working color space white point. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = ColorManagement, meta = (EditCondition = "ColorSpaceOverride != ETextureColorSpace::TCS_None"))
	ETextureChromaticAdaptationMethod ChromaticAdaptationMethod;

#if WITH_EDITOR
	/** Update the chromaticity coordinates member variables based on the color space choice (unless custom). */
	IMGMEDIA_API void UpdateColorSpaceChromaticities();
#endif
};

/* Engine-native color source settings container for media option. */
struct FNativeMediaSourceColorSettings : public IMediaOptions::FDataContainer
{
	/** Constructor */
	FNativeMediaSourceColorSettings();

	/** Updates the native settings from user-controlled settings. */
	void Update(const FMediaSourceColorSettings& InSettings);

	/** Color encoding override getter. */
	UE::Color::EEncoding GetEncodingOverride() const { return EncodingOverride; }

	/** Color space override getter. */
	const UE::Color::FColorSpace& GetColorSpaceOverride(const UE::Color::FColorSpace& InDefaultColorSpace) const;

	/** Chromatic adaptation getter. */
	UE::Color::EChromaticAdaptationMethod GetChromaticAdaptationMethod() const { return ChromaticAdaptationMethod; }

private:
	/** Manual source encoding override. */
	std::atomic<UE::Color::EEncoding> EncodingOverride;

	/** Manual source color space override. */
	TOptional<UE::Color::FColorSpace> ColorSpaceOverride;

	/** Chromatic adapation to be used on manual source color space override. */
	std::atomic<UE::Color::EChromaticAdaptationMethod> ChromaticAdaptationMethod;

	/** Protects color space override variable. */
	mutable FCriticalSection ColorSpaceCriticalSection;
};

/**
 * Media source for EXR image sequences.
 *
 * Image sequence media sources point to a directory that contains a series of
 * image files in which each image represents a single frame of the sequence.
 * BMP, EXR, PNG and JPG images are currently supported. EXR image sequences
 * are optimized for performance. The first frame of an image sequence is used
 * to determine the image dimensions (all formats) and frame rate (EXR only).
 *
 * The image sequence directory may contain sub-directories, which are called
 * 'proxies'. Proxies can be used to provide alternative media for playback
 * during development and testing of a game. One common scenario is the use
 * of low resolution versions of image sequence media on computers that are
 * too slow or don't have enough storage to play the original high-res media.
 */
UCLASS(BlueprintType, hidecategories=(Overrides, Playback))
class IMGMEDIA_API UImgMediaSource
	: public UBaseMediaSource
{
	GENERATED_BODY()

public:

	/** Default constructor. */
	UImgMediaSource();

public:

	/** If true, then relative Sequence Paths are relative to the project root directory. If false, then relative to the Content directory. */
	UPROPERTY()
	bool IsPathRelativeToProjectRoot_DEPRECATED;

	/** Overrides the default frame rate stored in the image files (0/0 = do not override). */
	UPROPERTY(BlueprintReadWrite, EditAnywhere, Category=Sequence, AdvancedDisplay)
	FFrameRate FrameRateOverride;

	/** Name of the proxy directory to use. */
	UPROPERTY(BlueprintReadWrite, EditAnywhere, Category=Sequence, AdvancedDisplay)
	FString ProxyOverride;

	/** If true, then any gaps in the sequence will be filled with blank frames. */
	UPROPERTY(BlueprintReadWrite, EditAnywhere, Category = Sequence)
	bool bFillGapsInSequence;

#if WITH_EDITORONLY_DATA

	/** This is only used so we can customize editing of SequencePath. */
	UPROPERTY(EditAnywhere, Transient, Category = Sequence)
	FImgMediaSourceCustomizationSequenceProxy SequenceProxy;

#endif // WITH_EDITORONLY_DATA

	/** Specification of a timecode associated with the start of the sequence. */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category="Timecode")
	FTimecode StartTimecode;

	/** Manual definition of media source color space & encoding. */
	UPROPERTY(BlueprintReadOnly, EditAnywhere, Category = "Sequence", meta = (DisplayAfter = "SequencePath", ShowOnlyInnerProperties))
	FMediaSourceColorSettings SourceColorSettings;

public:

	/**
	 * Get the names of available proxy directories.
	 *
	 * @param OutProxies Will contain the names of available proxy directories, if any.
	 * @see GetSequencePath
	 */
	UFUNCTION(BlueprintCallable, Category="ImgMedia|ImgMediaSource")
	void GetProxies(TArray<FString>& OutProxies) const;

	/**
	 * Get the path to the image sequence directory to be played. Supported tokens will be expanded.
	 *
	 * @return The file path.
	 * @see SetSequencePath
	 */
	UFUNCTION(BlueprintCallable, Category = "ImgMedia|ImgMediaSource")
	const FString GetSequencePath() const;

	/**
	 * Set the path to the image sequence directory this source represents.
	 *
	 * @param Path The path to an image file in the desired directory.
	 * @see GetSequencePath
	 */
	UFUNCTION(BlueprintCallable, Category="ImgMedia|ImgMediaSource")
	void SetSequencePath(const FString& Path);

	/**
	 * Set the path to the image sequence directory this source represents.
	 *
	 * @param Path The path to the desired image sequence directory. May contain supported tokens.
	 * @see GetSequencePath
	 */
	UFUNCTION(BlueprintCallable, Category = "ImgMedia|ImgMediaSource")
	void SetTokenizedSequencePath(const FString& Path);

	/**
	 * This object is using our img sequence.
	 *
	 * @param InActor Object using our img sequence.
	 */
	UFUNCTION(BlueprintCallable, Category = "ImgMedia|ImgMediaSource")
	void AddTargetObject(AActor* InActor);

	/**
	 * This object is no longer using our img sequence.
	 *
	 * @param InActor Object no longer using our img sequence.
	 */
	UFUNCTION(BlueprintCallable, Category = "ImgMedia|ImgMediaSource")
	void RemoveTargetObject(AActor* InActor);

	/**
	 * Get our mipmap info object.
	 *
	 * @return	Mipmap info object.
	 */
	const FImgMediaMipMapInfo* GetMipMapInfo() const { return MipMapInfo.Get(); }

public:

	//~ IMediaOptions interface

	virtual bool GetMediaOption(const FName& Key, bool DefaultValue) const override;
	virtual int64 GetMediaOption(const FName& Key, int64 DefaultValue) const override;
	virtual FString GetMediaOption(const FName& Key, const FString& DefaultValue) const override;
	virtual TSharedPtr<FDataContainer, ESPMode::ThreadSafe> GetMediaOption(const FName& Key, const TSharedPtr<FDataContainer, ESPMode::ThreadSafe>& DefaultValue) const override;
	virtual bool HasMediaOption(const FName& Key) const override;

public:

	//~ UMediaSource interface

	virtual FString GetUrl() const override;
	virtual bool Validate() const override;

#if WITH_EDITOR
	virtual void PostEditChangeProperty(FPropertyChangedEvent& PropertyChangedEvent) override;
#endif // WITH_EDITOR

public:

	//~ UObject interface

	virtual void Serialize(FArchive& Ar) override;

public:

	/* Returns the path after replacing the supported tokens */
	static FString ExpandSequencePathTokens(const FString& InPath);

	/* Returns a sanitized sequence path, but without expanding the tokens tokens */
	static FString SanitizeTokenizedSequencePath(const FString& InPath);

	/* Returns true if InPath is under InBasePath. If so, fills out OutRelativePath with the relative path between them */
	static bool IsPathUnderBasePath(const FString& InPath, const FString& InBasePath, FString& OutRelativePath);

public:

	/** Get the full path to the image sequence. */
	FString GetFullPath() const;

protected:

	/** The directory that contains the image sequence files.
	 *  
	 * - Relative paths will be with respect to the current Project directory. 
	 * - You may use {engine_dir} or {project_dir} tokens.
	 */
	UPROPERTY(BlueprintReadOnly, EditAnywhere, Category=Sequence, meta = (EditCondition = "false", EditConditionHides))
	FDirectoryPath SequencePath;

	/** MipMapInfo object to handle mip maps. */
	TSharedPtr<FImgMediaMipMapInfo, ESPMode::ThreadSafe> MipMapInfo;

	/** Native source color settings. */
	TSharedPtr<FNativeMediaSourceColorSettings, ESPMode::ThreadSafe> NativeSourceColorSettings;
};
