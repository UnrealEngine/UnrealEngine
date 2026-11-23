// Copyright Epic Games, Inc. All Rights Reserved.

#include "CQTest.h"

#include "ActiveSound.h"
#include "Audio/ActiveSoundCompletion.h"
#include "AudioDevice.h"
#include "AudioDeviceManager.h"
#include "AudioThread.h"
#include "Components/ActorTestSpawner.h"
#include "Components/AudioComponent.h"
#include "Containers/Set.h"
#include "GameFramework/Actor.h"
#include "Sound/SoundWaveProcedural.h"
#include "StandardDataStores/SubsonicActiveSoundDataStore.h"
#include "StandardDataStores/SubsonicActiveSoundInstance.h"
#include "StructUtils/InstancedStruct.h"
#include "SubsonicActiveSoundTestOwner.h"
#include "SubsonicDeviceUtils.h"
#include "SubsonicEventCollection.h"
#include "SubsonicEventCollectionObjects.h"
#include "SubsonicExecutor.h"
#include "SubsonicExecutorHost.h"
#include "SubsonicGeneratorSourceParameterStore.h"
#include "SubsonicHandles.h"
#include "SubsonicParameterStore.h"
#include "UObject/Package.h"
#include "UObject/UObjectIterator.h"
#include "UObject/UnrealType.h"

/**
 * Coverage of the Sound actions run by an executor: Play Sound playing under its handle with no UAudioComponent, a
 * released sound kept until its completion, stopped ones included, Execute On Finished running its event once and not
 * for a start the device rejected, a sound stopping with its owner or its executor even while still held, and a restart
 * giving way when its owner's actor sound parameters hand the name to a new sound. Completions are reported by hand, as
 * the device reports them, and settled by ticking the data store, so the tests do not depend on when the device ends a
 * sound.
 */
namespace UE::Subsonic::Test
{
	namespace ActiveSoundActionsTestPrivate
	{
		using FActionStruct = TInstancedStruct<Core::FSubsonicEventActionBase>;

		// The Sound actions are private to SubsonicEngine, so they are found, built and configured through reflection.
		const UScriptStruct* FindEngineStruct(const TCHAR* StructName)
		{
			return FindObject<UScriptStruct>(nullptr, *FString::Printf(TEXT("/Script/SubsonicEngine.%s"), StructName));
		}

		template <typename ValueType>
		ValueType* FindMember(const UScriptStruct& Struct, void* StructMemory, const FName MemberName)
		{
			const FProperty* Property = Struct.FindPropertyByName(MemberName);
			return Property ? Property->ContainerPtrToValuePtr<ValueType>(StructMemory) : nullptr;
		}

		// ESubsonicActiveSoundAccess::Add, which is private to SubsonicEngine.
		constexpr uint8 AccessAdd = 0;

		// A Sound action addressing the sound under HandleName.
		FActionStruct MakeAction(const TCHAR* StructName, const FName HandleName)
		{
			FActionStruct Action;
			if (const UScriptStruct* Struct = FindEngineStruct(StructName))
			{
				Action.InitializeAsScriptStruct(Struct);
				Action.GetMutable().SetAudioHandleName("Handle", HandleName);
			}
			return Action;
		}

		// A Play Sound action playing Sound under HandleName. With bAdd, each play is a new sound, releasing the one under
		// the name; otherwise the name's sound plays again.
		FActionStruct MakePlayAction(const FName HandleName, USoundWave* Sound, const bool bAdd)
		{
			FActionStruct Action = MakeAction(TEXT("SubsonicEventAction_ActiveSoundPlay"), HandleName);
			if (const UScriptStruct* Struct = Action.GetScriptStruct())
			{
				void* Memory = Action.GetMutableMemory();
				if (FGeneratorSourceContext* Context = FindMember<FGeneratorSourceContext>(*Struct, Memory, "Context"))
				{
					Context->Sound = Sound;
				}

				if (uint8* Access = bAdd ? FindMember<uint8>(*Struct, Memory, "Access") : nullptr)
				{
					*Access = AccessAdd;
				}
			}
			return Action;
		}

		// A Modify Sound action whose one Execute On Finished modifier executes EventName once the sound under HandleName finishes.
		FActionStruct MakeExecuteOnFinishedAction(const FName HandleName, const FName EventName)
		{
			FActionStruct Action = MakeAction(TEXT("SubsonicEventAction_ActiveSoundModify"), HandleName);
			const UScriptStruct* Struct = Action.GetScriptStruct();
			const UScriptStruct* ModifierStruct = FindEngineStruct(TEXT("SubsonicEventAction_ActiveSoundModifier_ExecuteOnFinished"));
			const FArrayProperty* ModifiersProperty = Struct ? CastField<FArrayProperty>(Struct->FindPropertyByName("Modifiers")) : nullptr;
			const FStructProperty* ModifierProperty = ModifiersProperty ? CastField<FStructProperty>(ModifiersProperty->Inner) : nullptr;
			if (!ModifierStruct || !ModifierProperty || ModifierProperty->Struct != FInstancedStruct::StaticStruct())
			{
				return Action;
			}

			// The property system sees each TInstancedStruct element as the FInstancedStruct it wraps.
			FScriptArrayHelper Modifiers(ModifiersProperty, ModifiersProperty->ContainerPtrToValuePtr<void>(Action.GetMutableMemory()));
			FInstancedStruct& Modifier = *reinterpret_cast<FInstancedStruct*>(Modifiers.GetRawPtr(Modifiers.AddValue()));
			Modifier.InitializeAs(ModifierStruct);
			if (FName* Event = FindMember<FName>(*ModifierStruct, Modifier.GetMutableMemory(), "Event"))
			{
				*Event = EventName;
			}
			return Action;
		}

		// The number of modifiers on a Modify Sound action, to check MakeExecuteOnFinishedAction built one.
		int32 CountModifiers(FActionStruct& Action)
		{
			const UScriptStruct* Struct = Action.GetScriptStruct();
			const FArrayProperty* ModifiersProperty = Struct ? CastField<FArrayProperty>(Struct->FindPropertyByName("Modifiers")) : nullptr;
			if (!ModifiersProperty)
			{
				return 0;
			}
			FScriptArrayHelper Modifiers(ModifiersProperty, ModifiersProperty->ContainerPtrToValuePtr<void>(Action.GetMutableMemory()));
			return Modifiers.Num();
		}

		void AddAction(USubsonicEventCollection& Collection, const FName EventName, FActionStruct&& Action)
		{
			Core::FSubsonicEventCollectionDefinition& Definition = Collection.GetMutableDefinition();
			if (!Definition.ContainsEvent(EventName))
			{
				Definition.AddEvent(EventName);
			}

			if (Core::FSubsonicEventActionDefinition* ActionDefinition = Definition.AddAction({ .Collection = Collection.GetHandle(), .EventName = EventName }))
			{
				ActionDefinition->SetAction(MoveTemp(Action));
			}
		}

		// A sound that needs no asset. A looping one plays until stopped; the other is a one-shot, which a release
		// leaves playing to its end. Only the duration makes it one (USoundBase::IsOneShot), however long it is fed.
		USoundWaveProcedural* MakeSound(const bool bLooping)
		{
			USoundWaveProcedural* Sound = NewObject<USoundWaveProcedural>(GetTransientPackage());
			Sound->NumChannels = 1;
			Sound->SetSampleRate(48000);
			Sound->Duration = bLooping ? INDEFINITELY_LOOPING_DURATION : 60.0f;
			Sound->bLooping = bLooping;
			return Sound;
		}

		bool HasMainAudioDevice()
		{
			const FAudioDeviceManager* DeviceManager = FAudioDeviceManager::Get();
			return DeviceManager && DeviceManager->GetMainAudioDeviceHandle().IsValid();
		}

		int32 CountAudioComponents()
		{
			int32 NumAudioComponents = 0;
			for (TObjectIterator<UAudioComponent> It; It; ++It)
			{
				++NumAudioComponents;
			}
			return NumAudioComponents;
		}

		// The sounds the main device plays under AudioComponentID and has not been asked to stop. Only answered at once
		// with the audio thread suspended, which runs the device's commands, this query included, on the calling thread.
		int32 CountSoundsPlayingOnDevice(const uint64 AudioComponentID)
		{
			FAudioDevice* AudioDevice = FAudioDeviceManager::Get()->GetMainAudioDeviceRaw();
			const TSharedRef<int32> NumSounds = MakeShared<int32>(0);
			AudioDevice->SendCommandToActiveSounds(AudioComponentID, [AudioDevice, NumSounds](FActiveSound& ActiveSound)
			{
				if (!AudioDevice->IsPendingStop(&ActiveSound))
				{
					++*NumSounds;
				}
			});
			return *NumSounds;
		}

		// A collection running on an executor on the main device, and the data store its sounds live in.
		class FSoundExecutor
		{
		public:
			~FSoundExecutor()
			{
				Host.Stop();

				// A completion reported by hand leaves its sound believing nothing plays, so dropping it stops nothing.
				// Whatever the device still plays under an id this test saw is stopped here instead.
				if (FAudioDevice* AudioDevice = FAudioDeviceManager::Get() ? FAudioDeviceManager::Get()->GetMainAudioDeviceRaw() : nullptr)
				{
					for (const uint64 AudioComponentID : SeenAudioComponentIDs)
					{
						AudioDevice->StopActiveSound(AudioComponentID);
					}
				}
			}

			// Starts Collection, its executor parented to Owner, or to the transient package when null.
			bool Start(USubsonicEventCollection& Collection, UObject* Owner = nullptr)
			{
				Collection.GetMutableDefinition().SyncAudioHandles();
				if (!Host.Start(Owner ? *Owner : *GetTransientPackage(), Spawner.GetWorld(), Collection))
				{
					return false;
				}

				Key = Core::FExecutorScopeKey(Host.GetExecutor()->GetExecutor());
				DataStore = FindDeviceSubsystem<USubsonicActiveSoundDataStore>(Key);
				return DataStore != nullptr;
			}

			void Execute(const FName EventName)
			{
				Host.GetExecutor()->ExecuteEvent(EventName, FSubsonicParameterStore());
			}

			// The sound actions address under Name, or null. Held, it outlives its removal from the data store.
			TSharedPtr<FSubsonicActiveSoundInstance> Find(const FName Name)
			{
				TSharedPtr<FSubsonicActiveSoundInstance> Sound = DataStore->FindActiveSound(Key, Name);
				if (Sound)
				{
					SeenAudioComponentIDs.Add(Sound->GetAudioComponentID());
				}
				return Sound;
			}

			// The sounds under Name this executor's data store entries track, addressable and released.
			int32 CountSounds(const FName Name)
			{
				int32 NumSounds = 0;
				DataStore->ForEachActiveSound(Key, [this, Name, &NumSounds](const FSubsonicActiveSoundInstance& Sound)
				{
					if (Sound.GetName() == Name)
					{
						SeenAudioComponentIDs.Add(Sound.GetAudioComponentID());
						++NumSounds;
					}
				});
				return NumSounds;
			}

			// Reports the completion of one playback of Sound, as the device does, and settles it, as the data store's
			// tick does. Sound leaves the data store when that was its last playback.
			void Complete(const FSubsonicActiveSoundInstance& Sound, const bool bFailedToStart = false)
			{
				{
					// The report is the audio thread's to make. Suspended, its work runs here, and the report reaches the
					// data store at once.
					FAudioThreadSuspendContext AudioThreadSuspend;
					::Audio::ReportActiveSoundComplete(Sound.GetAudioComponentID(), bFailedToStart);
				}
				Tick();
			}

			void Tick()
			{
				DataStore->Tick(0.0f);
			}

			FActorTestSpawner Spawner;
			FExecutorHost Host;
			USubsonicActiveSoundDataStore* DataStore = nullptr;
			Core::FExecutorScopeKey Key;
			TSet<uint64> SeenAudioComponentIDs;
		};
	} // namespace ActiveSoundActionsTestPrivate

	TEST_CLASS_WITH_FLAGS(SubsonicActiveSoundActionsTest, "Audio.Subsonic.Engine.ActiveSoundActions",
		EAutomationTestFlags::EditorContext | EAutomationTestFlags::ProductFilter)
	{
		TEST_METHOD(PlaySoundPlaysUnderItsHandleWithNoAudioComponent)
		{
			using namespace ActiveSoundActionsTestPrivate;

			if (!HasMainAudioDevice())
			{
				TestRunner->AddWarning(TEXT("There is no audio device for Play Sound to play on; skipping."));
				return;
			}

			// Runs the commands the device sends to the audio thread inline, so a sound it took is found under the id at once.
			FAudioThreadSuspendContext AudioThreadSuspend;
			const int32 NumAudioComponentsBefore = CountAudioComponents();

			USubsonicEventCollection* Collection = NewObject<USubsonicEventCollection>(GetTransientPackage());
			AddAction(*Collection, "Play", MakePlayAction("TestMusic", MakeSound(/*bLooping*/ false), /*bAdd*/ false));

			FSoundExecutor Executor;
			ASSERT_THAT(IsTrue(Executor.Start(*Collection)));
			Executor.Execute("Play");

			const TSharedPtr<FSubsonicActiveSoundInstance> Sound = Executor.Find("TestMusic");
			ASSERT_THAT(IsNotNull(Sound));
			ASSERT_THAT(IsTrue(Sound->IsPlaying()));

			ASSERT_THAT(AreEqual(1, CountSoundsPlayingOnDevice(Sound->GetAudioComponentID())));
			ASSERT_THAT(AreEqual(NumAudioComponentsBefore, CountAudioComponents()));
		}

		TEST_METHOD(AReleasedSoundStaysTrackedUntilItsCompletion)
		{
			using namespace ActiveSoundActionsTestPrivate;

			if (!HasMainAudioDevice())
			{
				TestRunner->AddWarning(TEXT("There is no audio device for Play Sound to play on; skipping."));
				return;
			}

			USubsonicEventCollection* Collection = NewObject<USubsonicEventCollection>(GetTransientPackage());
			AddAction(*Collection, "Play", MakePlayAction("TestReleased", MakeSound(/*bLooping*/ false), /*bAdd*/ true));

			FSoundExecutor Executor;
			ASSERT_THAT(IsTrue(Executor.Start(*Collection)));
			Executor.Execute("Play");
			const TSharedPtr<FSubsonicActiveSoundInstance> First = Executor.Find("TestReleased");
			ASSERT_THAT(IsNotNull(First));

			// The second play takes the name, and the first, a one-shot, plays on to its end.
			Executor.Execute("Play");
			const TSharedPtr<FSubsonicActiveSoundInstance> Second = Executor.Find("TestReleased");
			ASSERT_THAT(IsTrue(Second.IsValid() && Second != First));
			ASSERT_THAT(IsTrue(First->IsPlaying()));
			ASSERT_THAT(AreEqual(2, Executor.CountSounds("TestReleased")));

			Executor.Complete(*First);
			ASSERT_THAT(AreEqual(1, Executor.CountSounds("TestReleased")));
			ASSERT_THAT(IsTrue(Executor.Find("TestReleased") == Second));
		}

		TEST_METHOD(AStoppedSoundStillFinishesWhenItsNameIsReused)
		{
			using namespace ActiveSoundActionsTestPrivate;

			if (!HasMainAudioDevice())
			{
				TestRunner->AddWarning(TEXT("There is no audio device for Play Sound to play on; skipping."));
				return;
			}

			USubsonicEventCollection* Collection = NewObject<USubsonicEventCollection>(GetTransientPackage());
			AddAction(*Collection, "Play", MakePlayAction("TestStopped", MakeSound(/*bLooping*/ true), /*bAdd*/ true));
			AddAction(*Collection, "Stop", MakeAction(TEXT("SubsonicEventAction_ActiveSoundStop"), "TestStopped"));

			FSoundExecutor Executor;
			ASSERT_THAT(IsTrue(Executor.Start(*Collection)));
			Executor.Execute("Play");
			const TSharedPtr<FSubsonicActiveSoundInstance> First = Executor.Find("TestStopped");
			ASSERT_THAT(IsNotNull(First));

			bool bFirstFinished = false;
			First->SetFinishedListener(&bFirstFinished, FSubsonicActiveSoundInstance::FOnActiveSoundFinished::FDelegate::CreateLambda(
				[&bFirstFinished](FSubsonicActiveSoundInstance&, bool)
				{
					bFirstFinished = true;
				}));

			// Stopped, the first still owes its completion when the next play takes the name.
			Executor.Execute("Stop");
			ASSERT_THAT(IsFalse(First->IsPlaying()));
			ASSERT_THAT(IsTrue(First->IsAwaitingCompletion()));

			Executor.Execute("Play");
			ASSERT_THAT(AreEqual(2, Executor.CountSounds("TestStopped")));

			Executor.Complete(*First);
			ASSERT_THAT(IsTrue(bFirstFinished));
			ASSERT_THAT(AreEqual(1, Executor.CountSounds("TestStopped")));
		}

		TEST_METHOD(ExecuteOnFinishedRunsItsEventOnce)
		{
			using namespace ActiveSoundActionsTestPrivate;

			if (!HasMainAudioDevice())
			{
				TestRunner->AddWarning(TEXT("There is no audio device for Play Sound to play on; skipping."));
				return;
			}

			FActionStruct ListenAction = MakeExecuteOnFinishedAction("TestListened", "Done");
			ASSERT_THAT(AreEqual(1, CountModifiers(ListenAction)));

			// Done plays a new sound each time it runs, so the sounds under its name count its runs.
			USubsonicEventCollection* Collection = NewObject<USubsonicEventCollection>(GetTransientPackage());
			AddAction(*Collection, "Play", MakePlayAction("TestListened", MakeSound(/*bLooping*/ false), /*bAdd*/ false));
			AddAction(*Collection, "Listen", MoveTemp(ListenAction));
			AddAction(*Collection, "Done", MakePlayAction("TestDone", MakeSound(/*bLooping*/ false), /*bAdd*/ true));

			FSoundExecutor Executor;
			ASSERT_THAT(IsTrue(Executor.Start(*Collection)));
			Executor.Execute("Play");

			// Executed twice on the same sound, the action is still heard once.
			Executor.Execute("Listen");
			Executor.Execute("Listen");

			const TSharedPtr<FSubsonicActiveSoundInstance> Sound = Executor.Find("TestListened");
			ASSERT_THAT(IsNotNull(Sound));
			Executor.Complete(*Sound);

			ASSERT_THAT(IsNull(Executor.Find("TestListened")));
			ASSERT_THAT(AreEqual(1, Executor.CountSounds("TestDone")));
		}

		TEST_METHOD(AStartTheDeviceRejectedRunsNoExecuteOnFinished)
		{
			using namespace ActiveSoundActionsTestPrivate;

			if (!HasMainAudioDevice())
			{
				TestRunner->AddWarning(TEXT("There is no audio device for Play Sound to play on; skipping."));
				return;
			}

			USubsonicEventCollection* Collection = NewObject<USubsonicEventCollection>(GetTransientPackage());
			AddAction(*Collection, "Play", MakePlayAction("TestRejected", MakeSound(/*bLooping*/ false), /*bAdd*/ false));
			AddAction(*Collection, "Listen", MakeExecuteOnFinishedAction("TestRejected", "Done"));
			AddAction(*Collection, "Done", MakePlayAction("TestRejectedDone", MakeSound(/*bLooping*/ false), /*bAdd*/ true));

			FSoundExecutor Executor;
			ASSERT_THAT(IsTrue(Executor.Start(*Collection)));
			Executor.Execute("Play");
			Executor.Execute("Listen");

			const TSharedPtr<FSubsonicActiveSoundInstance> Sound = Executor.Find("TestRejected");
			ASSERT_THAT(IsNotNull(Sound));
			ASSERT_THAT(IsTrue(Sound->OnFinished().IsBound()));

			// The rejected sound settles and leaves the store, but never played, so it never finished either.
			Executor.Complete(*Sound, /*bFailedToStart*/ true);
			ASSERT_THAT(IsNull(Executor.Find("TestRejected")));
			ASSERT_THAT(AreEqual(0, Executor.CountSounds("TestRejectedDone")));
		}

		TEST_METHOD(ASoundStopsWhenItsOwnerIsDestroyed)
		{
			using namespace ActiveSoundActionsTestPrivate;

			if (!HasMainAudioDevice())
			{
				TestRunner->AddWarning(TEXT("There is no audio device for Play Sound to play on; skipping."));
				return;
			}

			// Runs the commands the device sends to the audio thread inline, so the device answers for the sound at once.
			FAudioThreadSuspendContext AudioThreadSuspend;

			USubsonicEventCollection* Collection = NewObject<USubsonicEventCollection>(GetTransientPackage());
			AddAction(*Collection, "Play", MakePlayAction("TestOwned", MakeSound(/*bLooping*/ true), /*bAdd*/ false));

			// An actor with no root component still owns the sounds an executor under it plays.
			FSoundExecutor Executor;
			AActor& Owner = Executor.Spawner.SpawnActor<AActor>();
			ASSERT_THAT(IsTrue(Executor.Start(*Collection, &Owner)));
			Executor.Execute("Play");

			const TSharedPtr<FSubsonicActiveSoundInstance> Sound = Executor.Find("TestOwned");
			ASSERT_THAT(IsNotNull(Sound));
			ASSERT_THAT(IsTrue(Sound->IsPlaying()));
			ASSERT_THAT(AreEqual(1, CountSoundsPlayingOnDevice(Sound->GetAudioComponentID())));

			Owner.Destroy();
			Executor.Tick();
			ASSERT_THAT(IsFalse(Sound->IsPlaying()));
			ASSERT_THAT(AreEqual(0, CountSoundsPlayingOnDevice(Sound->GetAudioComponentID())));

			// Stopped, it stays tracked until the device reports the stop.
			ASSERT_THAT(IsTrue(Sound->IsAwaitingCompletion()));
		}

		TEST_METHOD(UnregisteringTheExecutorStopsItsSounds)
		{
			using namespace ActiveSoundActionsTestPrivate;

			if (!HasMainAudioDevice())
			{
				TestRunner->AddWarning(TEXT("There is no audio device for Play Sound to play on; skipping."));
				return;
			}

			// Runs the commands the device sends to the audio thread inline, so the device answers for the sound at once.
			FAudioThreadSuspendContext AudioThreadSuspend;

			USubsonicEventCollection* Collection = NewObject<USubsonicEventCollection>(GetTransientPackage());
			AddAction(*Collection, "Play", MakePlayAction("TestUnregistered", MakeSound(/*bLooping*/ true), /*bAdd*/ false));

			FSoundExecutor Executor;
			ASSERT_THAT(IsTrue(Executor.Start(*Collection)));
			Executor.Execute("Play");

			// Held across the unregistration, as an action still using the sound may hold it: unregistering stops it all the
			// same, rather than leaving that to whoever drops it last.
			const TSharedPtr<FSubsonicActiveSoundInstance> Sound = Executor.Find("TestUnregistered");
			ASSERT_THAT(IsNotNull(Sound));
			ASSERT_THAT(AreEqual(1, CountSoundsPlayingOnDevice(Sound->GetAudioComponentID())));

			Executor.Host.Stop();
			ASSERT_THAT(AreEqual(0, Executor.CountSounds("TestUnregistered")));
			ASSERT_THAT(IsFalse(Sound->IsPlaying()));
			ASSERT_THAT(AreEqual(0, CountSoundsPlayingOnDevice(Sound->GetAudioComponentID())));

			// Released with its name, it never plays again.
			Sound->Play(0.0f);
			ASSERT_THAT(IsFalse(Sound->IsPlaying()));
			ASSERT_THAT(AreEqual(0, CountSoundsPlayingOnDevice(Sound->GetAudioComponentID())));
		}

		TEST_METHOD(AReplacementFromTheOwnersSoundParametersOvertakesTheRestart)
		{
			using namespace ActiveSoundActionsTestPrivate;

			if (!HasMainAudioDevice())
			{
				TestRunner->AddWarning(TEXT("There is no audio device for Play Sound to play on; skipping."));
				return;
			}

			// Runs the commands the device sends to the audio thread inline, so the device answers for the sounds at once.
			FAudioThreadSuspendContext AudioThreadSuspend;

			USubsonicEventCollection* Collection = NewObject<USubsonicEventCollection>(GetTransientPackage());
			AddAction(*Collection, "Play", MakePlayAction("TestReentrant", MakeSound(/*bLooping*/ true), /*bAdd*/ false));
			AddAction(*Collection, "Replace", MakePlayAction("TestReentrant", MakeSound(/*bLooping*/ true), /*bAdd*/ true));

			FSoundExecutor Executor;
			ASubsonicActiveSoundTestOwner& Owner = Executor.Spawner.SpawnActor<ASubsonicActiveSoundTestOwner>();
			ASSERT_THAT(IsTrue(Executor.Start(*Collection, &Owner)));
			Executor.Execute("Play");

			const TSharedPtr<FSubsonicActiveSoundInstance> Original = Executor.Find("TestReentrant");
			ASSERT_THAT(IsNotNull(Original));
			ASSERT_THAT(AreEqual(1, CountSoundsPlayingOnDevice(Original->GetAudioComponentID())));

			// Played again, the looping sound restarts, and while the restart gathers its owner's actor sound parameters, the
			// owner hands the name to a new sound, as an owner's Blueprint can.
			bool bReplaced = false;
			Owner.OnGetActorSoundParams = [&Executor, &bReplaced]()
			{
				if (!bReplaced)
				{
					bReplaced = true;
					Executor.Execute("Replace");
				}
			};

			// Taking the name of a looping sound stops it, and says so.
			TestRunner->AddExpectedMessagePlain(TEXT("Stopping released sound"), ELogVerbosity::Warning, EAutomationExpectedMessageFlags::Contains, 1);
			Executor.Execute("Play");
			Owner.OnGetActorSoundParams = nullptr;
			ASSERT_THAT(IsTrue(bReplaced));

			// The restart gave way to the replacement, so no looping sound is left playing with no handle to reach it.
			ASSERT_THAT(IsFalse(Original->IsPlaying()));
			ASSERT_THAT(AreEqual(0, CountSoundsPlayingOnDevice(Original->GetAudioComponentID())));

			const TSharedPtr<FSubsonicActiveSoundInstance> Replacement = Executor.Find("TestReentrant");
			ASSERT_THAT(IsTrue(Replacement.IsValid() && Replacement != Original));
			ASSERT_THAT(AreEqual(1, CountSoundsPlayingOnDevice(Replacement->GetAudioComponentID())));

			// Once the device reports the stop of the sound it replaced, the original settles away, the abandoned restart with it.
			Executor.Complete(*Original);
			ASSERT_THAT(AreEqual(1, Executor.CountSounds("TestReentrant")));
		}
	};
} // namespace UE::Subsonic::Test
