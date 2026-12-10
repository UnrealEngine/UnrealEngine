// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "MetaData/Record/EntityMetaDataComponentLevel.h"

class FPackageStructuredMetadataContext;

namespace verse
{
class component;
}

#if WITH_EDITORONLY_DATA

namespace UE::EntityMetaData::Record::Private
{

/**
 * The capture shared by Write::CaptureComponentLevel and Record::MakeDefaultsLevel.
 *
 * When:
 *   - Write::CaptureComponentLevel: a saved component, InSaveContext set;
 *   - Record::MakeDefaultsLevel: a class default object, InSaveContext null.
 *
 * InSaveContext is the save writing InComponent's level; it says which objects the save writes (see GetCapturedAssetPath).
 */
bool CaptureComponentLevelImpl(const verse::component& InComponent, const FPackageStructuredMetadataContext* InSaveContext, FComponentLevel& OutComponentLevel);

} // namespace UE::EntityMetaData::Record::Private

#endif // WITH_EDITORONLY_DATA
