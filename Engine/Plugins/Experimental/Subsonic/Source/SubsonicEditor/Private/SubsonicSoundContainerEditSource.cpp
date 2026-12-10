// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "SubsonicSoundContainerEditSource.h"

#include "Containers/UnrealString.h"
#include "Math/UnrealMathUtility.h"
#include "PropertyHandle.h"
#include "ScopedTransaction.h"
#include "SubsonicPlayModes.h"
#include "SubsonicSoundContainer.h"
#include "UObject/PropertyPortFlags.h"

#define LOCTEXT_NAMESPACE "SubsonicSoundContainerEditSource"


namespace UE::Subsonic::Editor
{
	namespace SoundContainerEditSourcePrivate
	{
		// One edit of the containers a property handle holds, in a transaction. Each write works on a copy of each object's
		// container and sets every object's own value through the handle, a drag's steps as Interactive changes.
		class FPropertySoundContainerEdit final : public ISoundContainerEdit
		{
		public:
			FPropertySoundContainerEdit(const TSharedRef<IPropertyHandle>& InPropertyHandle, const FText& Description)
				: PropertyHandle(InPropertyHandle)
				, Transaction(Description)
			{
			}

			virtual ~FPropertySoundContainerEdit() override
			{
				// A drag's last step goes out again as a finished change, which closes the drag, as a slider's release does. The
				// handle can stop resolving before then, as when the panel rebuilds its rows.
				if (!InteractiveValues.IsEmpty() && PropertyHandle->IsValidHandle())
				{
					PropertyHandle->SetPerObjectValues(InteractiveValues, EPropertyValueSetFlags::DefaultFlags);
				}

				// If nothing was written, then the edit leaves no undo entry.
				if (!bHasWritten)
				{
					Transaction.Cancel();
				}
			}

			virtual bool Write(TFunctionRef<void(FSoundContainer& Sounds, const PlayActionCardModel::FCardAction& Action)> WriteSounds, const ESoundContainerEditStep Step) override
			{
				if (!PropertyHandle->IsValidHandle())
				{
					return false;
				}

				// One value per object the panel shows, in the order the handle sets them.
				TArray<const void*> RawData;
				PropertyHandle->AccessRawData(RawData);
				if (RawData.IsEmpty() || RawData.Contains(nullptr))
				{
					return false;
				}

				TArray<FString> Values;
				Values.Reserve(RawData.Num());
				for (const void* Data : RawData)
				{
					FSoundContainer Sounds = *static_cast<const FSoundContainer*>(Data);
					WriteSounds(Sounds, PlayActionCardModel::FCardAction(Sounds));

					// The value is its own default, so every property is written out. Against no default, a value that is zero
					// or empty, as an emptied entry list or One Shot, is left out and keeps the old value on import.
					FSoundContainer::StaticStruct()->ExportText(Values.AddDefaulted_GetRef(), &Sounds, &Sounds, nullptr, PPF_None, nullptr);
				}

				const bool bIsInteractive = Step == ESoundContainerEditStep::Interactive;
				const EPropertyValueSetFlags::Type Flags = bIsInteractive ? EPropertyValueSetFlags::InteractiveChange : EPropertyValueSetFlags::DefaultFlags;
				if (PropertyHandle->SetPerObjectValues(Values, Flags) != FPropertyAccess::Success)
				{
					return false;
				}

				bHasWritten = true;
				InteractiveValues = bIsInteractive ? MoveTemp(Values) : TArray<FString>();
				return true;
			}

		private:
			TSharedRef<IPropertyHandle> PropertyHandle;
			FScopedTransaction Transaction;

			// The last Interactive step's values, which the edit's end sends again as its change.
			TArray<FString> InteractiveValues;

			bool bHasWritten = false;
		};
	} // namespace SoundContainerEditSourcePrivate

	void FSoundContainerEditSource::ForEachCardAction(TFunctionRef<void(const PlayActionCardModel::FCardAction& Action)> Visit) const
	{
		if (const TOptional<PlayActionCardModel::FCardAction> Action = FindCardAction())
		{
			Visit(*Action);
		}
	}

	void FSoundContainerEditSource::SetPlaybackMode(const ESubsonicPlaybackMode Mode) const
	{
		using namespace PlayActionCardModel;

		// A container without a playback mode, as Sound mode's MetaSound has none, or one a binding supplies whole, keeps its own.
		const auto TakesMode = [Mode](const FCardAction& Action)
		{
			const TOptional<ESubsonicPlaybackMode> CurrentMode = GetPlaybackMode(Action);
			return CurrentMode.IsSet() && CurrentMode.GetValue() != Mode && !IsContainerBound(Action);
		};

		bool bChangesAny = false;
		ForEachCardAction([&TakesMode, &bChangesAny](const FCardAction& Action)
		{
			bChangesAny |= TakesMode(Action);
		});
		if (!bChangesAny)
		{
			return;
		}

		if (const TUniquePtr<ISoundContainerEdit> Edit = BeginEdit(LOCTEXT("SetPlaybackModeTransaction", "Set Playback Mode")))
		{
			Edit->Write([&TakesMode, Mode](FSoundContainer& Sounds, const FCardAction& Action)
			{
				if (TakesMode(Action))
				{
					Sounds.PlaybackMode = Mode;
				}
			}, ESoundContainerEditStep::Final);
		}
	}

	FText FSoundContainerEditSource::GetReadOnlyToolTip() const
	{
		return FText::GetEmpty();
	}

	FText FSoundContainerEditSource::DescribeKnobBinding(const PlayActionCardModel::FKnobTarget& Target) const
	{
		return FText::GetEmpty();
	}

	FName FSoundContainerEditSource::FindKnobBinding(const PlayActionCardModel::FKnobTarget& Target) const
	{
		return NAME_None;
	}

	bool FSoundContainerEditSource::CanBindKnob(const PlayActionCardModel::FKnobTarget& Target) const
	{
		return false;
	}

	FText FSoundContainerEditSource::FindKnobBindBlockedReason(const PlayActionCardModel::FKnobTarget& Target) const
	{
		return FText::GetEmpty();
	}

	TSharedPtr<SWidget> FSoundContainerEditSource::MakeKnobBindButton(const PlayActionCardModel::FKnobTarget& Target, TFunction<bool()> IsHoverSpaceHovered) const
	{
		return nullptr;
	}

	TSharedPtr<SWidget> FSoundContainerEditSource::MakeKnobBindingMenu(const PlayActionCardModel::FKnobTarget& Target) const
	{
		return nullptr;
	}

	TSharedPtr<SWidget> FSoundContainerEditSource::MakeWaveBindButton(int32 EntryIndex, TFunction<bool()> IsLaneHovered) const
	{
		return nullptr;
	}

	bool FSoundContainerEditSource::CanEditKnob(const PlayActionCardModel::FKnobTarget& Target) const
	{
		const TOptional<PlayActionCardModel::FCardAction> Action = FindCardAction();
		return Action && CanEditKnobOf(*Action, Target);
	}

	bool FSoundContainerEditSource::CanEditKnobRandomization(const PlayActionCardModel::FKnobTarget& Target) const
	{
		const TOptional<PlayActionCardModel::FCardAction> Action = FindCardAction();
		return Action && CanEditKnobRandomizationOf(*Action, Target);
	}

	bool FSoundContainerEditSource::CanEditKnobOf(const PlayActionCardModel::FCardAction& Action, const PlayActionCardModel::FKnobTarget& Target) const
	{
		using namespace PlayActionCardModel;

		return !IsReadOnly() && IsKnobApplied(Action, Target.Knob) && !IsKnobBound(Action, Target) && !IsKnobHeldAtDefault(Action, Target);
	}

	bool FSoundContainerEditSource::CanEditKnobRandomizationOf(const PlayActionCardModel::FCardAction& Action, const PlayActionCardModel::FKnobTarget& Target) const
	{
		using namespace PlayActionCardModel;

		return !IsReadOnly() && CanRandomizeKnob(Target) && IsKnobApplied(Action, Target.Knob) && !IsContainerBound(Action) && !IsKnobHeldAtDefault(Action, Target);
	}

	void FSoundContainerEditSource::ResetKnob(const PlayActionCardModel::FKnobTarget& Target, const PlayActionCardModel::FKnobSpec& Spec) const
	{
		using namespace PlayActionCardModel;

		// If the value can randomize, then its randomizing goes back to its default too: off, with no offset, so the knob returns
		// to its value alone. A value the knob cannot edit, such as one a binding drives, keeps it, and each container keeps the
		// default within its own window.
		const auto GetDefaultValue = [&Spec, &Target](const FCardAction& Action)
		{
			return ClampKnobToWindow(Spec, GetEditableEntryTimes(Action, Target.EntryIndex), ClampKnobValue(Spec, GetKnobDefaultValue(Target.Knob)));
		};
		const auto ResetsValue = [this, &Target, &GetDefaultValue](const FCardAction& Action)
		{
			return CanEditKnobOf(Action, Target) && ReadKnobValue(Action.Sounds, Target) != GetDefaultValue(Action);
		};
		const auto ResetsRandomizing = [this, &Target](const FCardAction& Action)
		{
			return CanEditKnobRandomizationOf(Action, Target) && IsKnobRandomized(Action.Sounds, Target);
		};

		bool bResetsAny = false;
		ForEachCardAction([&ResetsValue, &ResetsRandomizing, &bResetsAny](const FCardAction& Action)
		{
			bResetsAny |= ResetsValue(Action) || ResetsRandomizing(Action);
		});
		if (!bResetsAny)
		{
			return;
		}

		if (const TUniquePtr<ISoundContainerEdit> Edit = BeginEdit(FText::Format(LOCTEXT("ResetKnobTransaction", "Reset {0}"), Spec.Caption)))
		{
			Edit->Write([&Target, &GetDefaultValue, &ResetsValue, &ResetsRandomizing](FSoundContainer& Sounds, const FCardAction& Action)
			{
				// Weighed before either write, as both read the container the writes change.
				const bool bResetsValue = ResetsValue(Action);
				const bool bResetsRandomizing = ResetsRandomizing(Action);
				const float DefaultValue = GetDefaultValue(Action);
				if (bResetsValue)
				{
					WriteKnobValue(Sounds, Target, DefaultValue);
				}
				if (bResetsRandomizing)
				{
					WriteKnobRandomized(Sounds, Target, false);
				}
			}, ESoundContainerEditStep::Final);
		}
	}

	void FSoundContainerEditSource::SetKnobRandomOffset(const PlayActionCardModel::FKnobTarget& Target, const float Offset) const
	{
		using namespace PlayActionCardModel;

		const float NewOffset = FMath::Max(0.0f, Offset);
		const auto TakesOffset = [this, &Target, NewOffset](const FCardAction& Action)
		{
			return IsKnobRandomized(Action.Sounds, Target) && CanEditKnobRandomizationOf(Action, Target) && ReadKnobRandomOffset(Action.Sounds, Target) != NewOffset;
		};

		bool bChangesAny = false;
		ForEachCardAction([&TakesOffset, &bChangesAny](const FCardAction& Action)
		{
			bChangesAny |= TakesOffset(Action);
		});
		if (!bChangesAny)
		{
			return;
		}

		if (const TUniquePtr<ISoundContainerEdit> Edit = BeginEdit(FText::Format(LOCTEXT("SetKnobRandomOffsetTransaction", "Set {0} Random Offset"), GetKnobSpec(Target.Knob, 0.0f).Caption)))
		{
			Edit->Write([&Target, &TakesOffset, NewOffset](FSoundContainer& Sounds, const FCardAction& Action)
			{
				if (TakesOffset(Action))
				{
					WriteKnobRandomOffset(Sounds, Target, NewOffset);
				}
			}, ESoundContainerEditStep::Final);
		}
	}

	void FSoundContainerEditSource::SetKnobRandomized(const PlayActionCardModel::FKnobTarget& Target, const bool bRandomize) const
	{
		using namespace PlayActionCardModel;

		const auto TakesRandomizing = [this, &Target, bRandomize](const FCardAction& Action)
		{
			return CanEditKnobRandomizationOf(Action, Target) && IsKnobRandomized(Action.Sounds, Target) != bRandomize;
		};

		bool bChangesAny = false;
		ForEachCardAction([&TakesRandomizing, &bChangesAny](const FCardAction& Action)
		{
			bChangesAny |= TakesRandomizing(Action);
		});
		if (!bChangesAny)
		{
			return;
		}

		const FText Caption = GetKnobSpec(Target.Knob, 0.0f).Caption;
		const FText Description = bRandomize
			? FText::Format(LOCTEXT("RandomizeKnobTransaction", "Randomize {0}"), Caption)
			: FText::Format(LOCTEXT("StopRandomizingKnobTransaction", "Stop Randomizing {0}"), Caption);
		if (const TUniquePtr<ISoundContainerEdit> Edit = BeginEdit(Description))
		{
			Edit->Write([&Target, &TakesRandomizing, bRandomize](FSoundContainer& Sounds, const FCardAction& Action)
			{
				if (TakesRandomizing(Action))
				{
					WriteKnobRandomized(Sounds, Target, bRandomize);
				}
			}, ESoundContainerEditStep::Final);
		}
	}

	void FSoundContainerEditSource::SetKnobValue(const PlayActionCardModel::FKnobTarget& Target, const PlayActionCardModel::FKnobSpec& Spec, const float Value) const
	{
		using namespace PlayActionCardModel;

		// Each container keeps the value within its own window. One whose value a binding drives keeps that, and one whose
		// settings leave the value out, as a loop leaves out its window's end, keeps its own.
		const auto GetKnobValue = [&Spec, &Target, Value](const FCardAction& Action)
		{
			return ClampKnobToWindow(Spec, GetEditableEntryTimes(Action, Target.EntryIndex), ClampKnobValue(Spec, Value));
		};
		const auto TakesValue = [&Target, &GetKnobValue](const FCardAction& Action)
		{
			return IsKnobApplied(Action, Target.Knob) && !IsKnobBound(Action, Target) && ReadKnobValue(Action.Sounds, Target) != GetKnobValue(Action);
		};

		bool bChangesAny = false;
		ForEachCardAction([&TakesValue, &bChangesAny](const FCardAction& Action)
		{
			bChangesAny |= TakesValue(Action);
		});
		if (!bChangesAny)
		{
			return;
		}

		if (const TUniquePtr<ISoundContainerEdit> Edit = BeginEdit(FText::Format(LOCTEXT("SetKnobTransaction", "Set {0}"), Spec.Caption)))
		{
			Edit->Write([&Target, &GetKnobValue, &TakesValue](FSoundContainer& Sounds, const FCardAction& Action)
			{
				if (TakesValue(Action))
				{
					WriteKnobValue(Sounds, Target, GetKnobValue(Action));
				}
			}, ESoundContainerEditStep::Final);
		}
	}

	void FSoundContainerEditSource::DragKnobValue(const PlayActionCardModel::FKnobTarget& Target, const PlayActionCardModel::FKnobSpec& Spec, const float Value)
	{
		using namespace PlayActionCardModel;

		// Each container keeps the value within its own window, and one that leaves the value out or whose value a binding drives
		// keeps its own, as SetKnobValue weighs them.
		const auto GetKnobValue = [&Spec, &Target, Value](const FCardAction& Action)
		{
			return ClampKnobToWindow(Spec, GetEditableEntryTimes(Action, Target.EntryIndex), ClampKnobValue(Spec, Value));
		};
		const auto TakesValue = [&Target](const FCardAction& Action)
		{
			return IsKnobApplied(Action, Target.Knob) && !IsKnobBound(Action, Target);
		};

		if (!PendingDragEdit.IsValid())
		{
			// Opened by the first change, so a press that moves nothing leaves no undo entry.
			bool bChangesAny = false;
			ForEachCardAction([&Target, &GetKnobValue, &TakesValue, &bChangesAny](const FCardAction& Action)
			{
				bChangesAny |= TakesValue(Action) && ReadKnobValue(Action.Sounds, Target) != GetKnobValue(Action);
			});
			if (!bChangesAny)
			{
				return;
			}

			const TOptional<FCardAction> Action = FindCardAction();
			PendingDragStartValue = Action ? ReadKnobValue(Action->Sounds, Target) : GetKnobDefaultValue(Target.Knob);
			PendingDragEdit = BeginEdit(FText::Format(LOCTEXT("SetKnobTransaction", "Set {0}"), Spec.Caption));
			if (!PendingDragEdit.IsValid())
			{
				return;
			}
		}

		PendingDragEdit->Write([&Target, &GetKnobValue, &TakesValue](FSoundContainer& Sounds, const FCardAction& Action)
		{
			if (TakesValue(Action))
			{
				WriteKnobValue(Sounds, Target, GetKnobValue(Action));
			}
		}, ESoundContainerEditStep::Interactive);
	}

	bool FSoundContainerEditSource::BeginKnobOffsetDrag(const PlayActionCardModel::FKnobTarget& Target, const PlayActionCardModel::FKnobSpec& Spec)
	{
		using namespace PlayActionCardModel;

		if (PendingOffsetDrag.IsSet() || PendingDragEdit.IsValid())
		{
			return PendingOffsetDrag.IsSet();
		}

		const TOptional<FCardAction> Action = FindCardAction();
		if (!Action || !CanEditKnobRandomizationOf(*Action, Target) || IsKnobBypassed(Spec, ReadKnobValue(Action->Sounds, Target)))
		{
			return false;
		}

		// The drag starts from the value's own arc position, where the knob anchors it, rather than from where the drag's first
		// report puts the knob, which already holds the first movement.
		const float Value = ReadKnobValue(Action->Sounds, Target);
		const float Offset = IsKnobRandomized(Action->Sounds, Target) ? ReadKnobRandomOffset(Action->Sounds, Target) : 0.0f;
		PendingOffsetDrag = FPendingOffsetDrag
		{
			.UpperArcAtPress = KnobValueToArcPosition(Spec, Value + Offset),
			.DragArcAtPress = KnobValueToArcPosition(Spec, Value)
		};
		return true;
	}

	void FSoundContainerEditSource::DragKnobOffset(const PlayActionCardModel::FKnobTarget& Target, const PlayActionCardModel::FKnobSpec& Spec, const float ArcPosition)
	{
		using namespace PlayActionCardModel;

		const TOptional<FCardAction> Action = FindCardAction();
		if (!Action || !PendingOffsetDrag.IsSet())
		{
			return;
		}

		// The top of the span follows the drag from where it stood as the drag began, so the band's end moves with the mouse.
		const float UpperArcPosition = FMath::Clamp(PendingOffsetDrag->UpperArcAtPress + (ArcPosition - PendingOffsetDrag->DragArcAtPress), 0.0f, 1.0f);
		const float Offset = ArcPositionToKnobRandomOffset(Spec, ReadKnobValue(Action->Sounds, Target), UpperArcPosition);
		const auto TakesOffset = [this, &Target, Offset](const FCardAction& EachAction)
		{
			return CanEditKnobRandomizationOf(EachAction, Target) && !(IsKnobRandomized(EachAction.Sounds, Target) && ReadKnobRandomOffset(EachAction.Sounds, Target) == Offset);
		};

		if (!PendingDragEdit.IsValid())
		{
			// Opened by the first change, so a press that moves nothing leaves no undo entry.
			bool bChangesAny = false;
			ForEachCardAction([&TakesOffset, &bChangesAny](const FCardAction& EachAction)
			{
				bChangesAny |= TakesOffset(EachAction);
			});
			if (!bChangesAny)
			{
				return;
			}

			PendingDragEdit = BeginEdit(FText::Format(LOCTEXT("SetKnobRandomOffsetTransaction", "Set {0} Random Offset"), Spec.Caption));
			if (!PendingDragEdit.IsValid())
			{
				return;
			}
		}

		// An Alt drag of a value that does not randomize yet turns randomizing on in the same edit.
		PendingDragEdit->Write([&Target, &TakesOffset, Offset](FSoundContainer& Sounds, const FCardAction& EachAction)
		{
			if (TakesOffset(EachAction))
			{
				WriteKnobRandomized(Sounds, Target, true);
				WriteKnobRandomOffset(Sounds, Target, Offset);
			}
		}, ESoundContainerEditStep::Interactive);
	}

	float FSoundContainerEditSource::GetDragStartValue(const PlayActionCardModel::FKnobTarget& Target) const
	{
		if (PendingDragEdit.IsValid())
		{
			return PendingDragStartValue;
		}

		const TOptional<PlayActionCardModel::FCardAction> Action = FindCardAction();
		return Action ? PlayActionCardModel::ReadKnobValue(Action->Sounds, Target) : PlayActionCardModel::GetKnobDefaultValue(Target.Knob);
	}

	void FSoundContainerEditSource::EndDrag()
	{
		PendingDragEdit.Reset();
		PendingOffsetDrag.Reset();
	}

	bool FSoundContainerEditSource::IsDragging() const
	{
		return PendingDragEdit.IsValid();
	}

	bool FSoundContainerEditSource::IsDraggingKnobOffset() const
	{
		return PendingOffsetDrag.IsSet();
	}

	FPropertySoundContainerSource::FPropertySoundContainerSource(const TSharedRef<IPropertyHandle>& InPropertyHandle)
		: PropertyHandle(InPropertyHandle)
	{
	}

	TOptional<PlayActionCardModel::FCardAction> FPropertySoundContainerSource::FindCardAction() const
	{
		const TArray<FSoundContainer*> Containers = GetContainers();
		if (Containers.IsEmpty())
		{
			return { };
		}
		return PlayActionCardModel::FCardAction(*Containers[0]);
	}

	void FPropertySoundContainerSource::ForEachCardAction(TFunctionRef<void(const PlayActionCardModel::FCardAction& Action)> Visit) const
	{
		for (const FSoundContainer* Sounds : GetContainers())
		{
			Visit(PlayActionCardModel::FCardAction(*Sounds));
		}
	}

	bool FPropertySoundContainerSource::IsReadOnly() const
	{
		return !PropertyHandle->IsValidHandle() || PropertyHandle->IsEditConst();
	}

	TUniquePtr<ISoundContainerEdit> FPropertySoundContainerSource::BeginEdit(const FText& Description) const
	{
		if (IsReadOnly())
		{
			return nullptr;
		}

		return MakeUnique<SoundContainerEditSourcePrivate::FPropertySoundContainerEdit>(PropertyHandle, Description);
	}

	TArray<FSoundContainer*> FPropertySoundContainerSource::GetContainers() const
	{
		TArray<FSoundContainer*> Containers;

		// A handle that no longer resolves would pass a null node on from AccessRawData.
		if (!PropertyHandle->IsValidHandle())
		{
			return Containers;
		}

		TArray<void*> RawData;
		PropertyHandle->AccessRawData(RawData);
		for (void* Data : RawData)
		{
			if (Data)
			{
				Containers.Add(static_cast<FSoundContainer*>(Data));
			}
		}
		return Containers;
	}
} // namespace UE::Subsonic::Editor

#undef LOCTEXT_NAMESPACE
