// Copyright Epic Games, Inc. All Rights Reserved.

#include "resourceloader/MetaHumanResourceLoaderHub.h"
#include "resourceloader/MetaHumanFileResourceLoader.h"

IMetaHumanFileResourceLoader* FMetaHumanResourceLoaderHub::ResourceLoader = nullptr;

void FMetaHumanResourceLoaderHub::Install(IMetaHumanFileResourceLoader* InResourceLoader)
{
	ResourceLoader = InResourceLoader;
}

IMetaHumanFileResourceLoader& FMetaHumanResourceLoaderHub::GetResourceLoader()
{
	return ResourceLoader ? *ResourceLoader : FallbackFileLoader();
}

IMetaHumanFileResourceLoader& FMetaHumanResourceLoaderHub::FallbackFileLoader()
{
	static FMetaHumanFileResourceLoader GFallback;
	return GFallback;
}
