// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "EntityVerseTagHolderWrapper.h"

#include "Entity.h"
#include "Tag.h"
#include "TagComponent.h"
#include "VerseTagTypeInfoContainer.h"

namespace UE::SceneGraphEditorUIUtil
{
FEntityVerseTagHolderWrapper::FEntityVerseTagHolderWrapper(verse::entity* EntityIn)
	: EntityWeak(EntityIn)
{
}

bool FEntityVerseTagHolderWrapper::IsValid() const
{
	return EntityWeak.IsValid();
}

bool FEntityVerseTagHolderWrapper::HasTagData() const
{
	return EntityWeak.IsValid() && EntityWeak->HasComponentOfType<verse::tag_component>();
}
 
void FEntityVerseTagHolderWrapper::InitializeTagData()
{
	verse::entity* Entity = EntityWeak.Get();
	if (!Entity) { return; }

	if (!Entity->HasComponentOfType<verse::tag_component>())
	{
		UE::SceneGraphAPI::CreateComponent(Entity, verse::tag_component::StaticClass());
	}
}
 
void FEntityVerseTagHolderWrapper::RemoveTagData()
{
	verse::entity* Entity = EntityWeak.Get();
	if (!Entity) { return; }

	if (verse::tag_component* TagComponent = Entity->GetComponentByType<verse::tag_component>())
	{
		UE::SceneGraphAPI::RemoveComponent(Entity, TagComponent);
	}
}

void FEntityVerseTagHolderWrapper::MarkAsTransactionalForTagChange()
{
	verse::entity* Entity = EntityWeak.Get();
	if (!Entity) { return; }

	if (verse::tag_component* TagComponent = Entity->GetComponentByType<verse::tag_component>())
	{
		TagComponent->SetFlags(RF_Transactional);
	}
}

bool FEntityVerseTagHolderWrapper::GetValidTagTypeInfos(TArray<FVerseTagTypeInfo>& TagTypeInfosOut) const
{
	verse::entity* Entity = EntityWeak.Get();
	if (!Entity) { return false; }

	if (verse::tag_component* TagComponent = Entity->GetComponentByType<verse::tag_component>())
	{
		for (auto It = TagComponent->CreateTypeInfoIterator(); It; ++It)
		{
			const FVerseTagTypeInfo TagTypeInfo = *It;
			if (TagTypeInfo.IsValid())
			{
				TagTypeInfosOut.Add(*It);
			}
		}
		return true;
	}
	return false;
}
 
bool FEntityVerseTagHolderWrapper::ContainsTag(const FVerseTagTypeInfo& Tag) const
{
	verse::entity* Entity = EntityWeak.Get();
	if (!Entity) { return false; }

	if (verse::tag_component* TagComponent = Entity->GetComponentByType<verse::tag_component>())
	{
		return TagComponent->ContainsTag(Tag.GetInternalType().Get()) == TOptional<EVerseTrue>{ EVerseTrue::Value };
	}
	return false;
}

bool FEntityVerseTagHolderWrapper::AddTag(const FVerseTagTypeInfo& Tag)
{
	verse::entity* Entity = EntityWeak.Get();
	if (!Entity) { return false; }

	if (verse::tag_component* TagComponent = Entity->GetComponentByType<verse::tag_component>())
	{
		TagComponent->Modify();
		FTagComponentEditorUtil::AddCDOTagOfType(TagComponent, Tag);
		return true;
	}
	return false;
}
 
bool FEntityVerseTagHolderWrapper::RemoveTag(const FVerseTagTypeInfo& Tag)
{
	verse::entity* Entity = EntityWeak.Get();
	if (!Entity) { return false; }

	if (verse::tag_component* TagComponent = Entity->GetComponentByType<verse::tag_component>())
	{
		TagComponent->Modify();
		return FTagComponentEditorUtil::RemoveTagsOfType(TagComponent, Tag);
	}
	return false;
}

bool FEntityVerseTagHolderWrapper::ClearTags()
{
	verse::entity* Entity = EntityWeak.Get();
	if (!Entity) { return false; }

	if (verse::tag_component* TagComponent = Entity->GetComponentByType<verse::tag_component>())
	{
		TagComponent->Modify();
		FTagComponentEditorUtil::ClearTags(TagComponent);
		return true;
	}
	return false;
}
}//end namespace UE::SceneGraphEditorUIUtil