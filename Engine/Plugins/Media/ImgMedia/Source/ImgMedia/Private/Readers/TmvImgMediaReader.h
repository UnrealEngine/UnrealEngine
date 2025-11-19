// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Containers/ContainersFwd.h"
#include "IImgMediaReader.h"

class FImgMediaLoader;
class FTmvMediaFrameMipBufferPool;
class ITmvMediaDecoderFactory;

namespace UE::ImgMedia
{
	class FTmvParserPool;
	class FTmvDecoderPool;
}

/**
 * Implements an img reader wrapper for Tmv Decoders.
 */
class FTmvImgMediaReader final : public IImgMediaReader
{
public:

	/**
	 * Create and initialize a new instance.
	 *
	 * @param InLoader Parent loader.
	 * @param InDecoderFactory Decoder factory.
	 */
	FTmvImgMediaReader(const TSharedRef<FImgMediaLoader>& InLoader, const TSharedRef<ITmvMediaDecoderFactory>& InDecoderFactory);

	virtual ~FTmvImgMediaReader() override;

	/** Get the list of supported file extensions for TMV decoders. */
	static TArray<FString> GetSupportedFileExtensions();

	static bool IsFileExtensionSupported(const FString& InExtension);
	
	/** Creates a reader of the appropriate type depending on the context (input file, settings, etc). */
	static TSharedPtr<IImgMediaReader> CreateReader(const TSharedRef<FImgMediaLoader>& InLoader, const FString& InFirstImageInSequencePath);

public:
	//~ Begin IImgMediaReader
	virtual bool GetFrameInfo(const FString& InImagePath, FImgMediaFrameInfo& OutInfo) override;
	virtual bool ReadFrame(int32 InFrameId, const TMap<int32, FImgMediaTileSelection>& InMipTiles, TSharedPtr<FImgMediaFrame, ESPMode::ThreadSafe> OutFrame) override;
	virtual void CancelFrame(int32 InFrameNumber) override {};
	virtual void UncancelFrame(int32 InFrameNumber) override {};
	//~ End IImgMediaReader

private:
	/** Parent loader. */
	TWeakPtr<FImgMediaLoader> LoaderWeak;

	/** Decoder factory to create decoders on demand. */
	TSharedRef<ITmvMediaDecoderFactory> DecoderFactory;

	/** Parser Pool for this image reader. We need a parser per worker thread. */
	TSharedPtr<UE::ImgMedia::FTmvParserPool> ParserPool;

	/** Decoder Pool for this image reader. We need a decoder per worker thread. */
	TSharedPtr<UE::ImgMedia::FTmvDecoderPool> DecoderPool;

	/** Texture Sample Buffer Pool for this image reader. */
	TSharedPtr<FTmvMediaFrameMipBufferPool> FrameMipBufferPool;
};