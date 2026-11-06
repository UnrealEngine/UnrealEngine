// Copyright Epic Games, Inc. All Rights Reserved.

#include "VersePathRegistryView.h"

namespace UE::Editor::DataStorage
{
	namespace Private
	{
		class FGlobalVersePathRegistryView final : public IVersePathRegistryView
		{
		public:
			virtual bool TryGetPathData(UE::VersePathRegistry::FPathHandle Handle, UE::VersePathRegistry::FPathData& OutPathData) const override
			{
				return UE::VersePathRegistry::FVersePathRegistry::Get().TryGetPathData(Handle, OutPathData);
			}

			virtual void ForEachPath(TFunctionRef<void(UE::VersePathRegistry::FPathHandle, const UE::VersePathRegistry::FPathData&)> Visitor) const override
			{
				UE::VersePathRegistry::FVersePathRegistry::Get().ForEachPath(Visitor);
			}

			virtual UE::VersePathRegistry::FOnVersePathRegistryUpdated& OnRegistryUpdated() override
			{
				return UE::VersePathRegistry::FVersePathRegistry::Get().OnRegistryUpdated();
			}
		};
	} // namespace Private

	IVersePathRegistryView& GetGlobalVersePathRegistryView()
	{
		static Private::FGlobalVersePathRegistryView View;
		return View;
	}
} // namespace UE::Editor::DataStorage
