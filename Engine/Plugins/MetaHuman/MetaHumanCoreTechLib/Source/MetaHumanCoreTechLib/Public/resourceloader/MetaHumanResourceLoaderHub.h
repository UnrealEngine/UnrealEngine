// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "resourceloader/IMetaHumanFileResourceLoader.h"

class FMetaHumanResourceLoaderHub
{
public:
	/** Install a process-wide loader for the singleton */
	static void Install(IMetaHumanFileResourceLoader* InResourceLoader);

	/** Access the active loader. Never null. */
	static IMetaHumanFileResourceLoader& GetResourceLoader();

private:
	FMetaHumanResourceLoaderHub() = default;
	FMetaHumanResourceLoaderHub(const FMetaHumanResourceLoaderHub&) = delete;
	FMetaHumanResourceLoaderHub& operator=(const FMetaHumanResourceLoaderHub&) = delete;

	static IMetaHumanFileResourceLoader& FallbackFileLoader();
	
	static IMetaHumanFileResourceLoader* ResourceLoader;
};
