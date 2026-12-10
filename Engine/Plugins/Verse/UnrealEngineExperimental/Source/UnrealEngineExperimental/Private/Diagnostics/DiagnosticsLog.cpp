// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Diagnostics/DiagnosticsLog.h"
#include "Diagnostics/ScriptDiagnosticMessage.h"
#include "Engine/Engine.h"
#include "ILocalizableMessageModule.h"
#include "ISolarisModule.h"
#include "IVerseModule.h"
#include "Colors/VerseColor.h"
#include "LocalizableMessage.h"
#include "LocalizableMessageProcessor.h"
#include "LocalizationContext.h"
#include "Localization/VerseLocalizationProcessor.h"
#include "Localization/VerseMessage.h"
#include "Misc/ConfigCacheIni.h"
#include "Misc/CoreMisc.h"
#include "Misc/Optional.h"
#include "Misc/StringBuilder.h"
#include "Templates/NonNullPointer.h"
#include "VerseContentScope.h"
#include "VerseDiagnostic.h"
#include "VersePredicts.h"
#include "VerseStm.h"
#include "VerseVM/VVMDiagnostic.h"
#include "VerseVM/VVMRuntimeError.h"
#include "VisualLogger/VisualLogger.h"

#include "Verse.h"
#include "Temporary.Diagnostics.log.gen.ipp"
#include "Temporary.Diagnostics.log_channel.gen.ipp"
#include "Temporary.Diagnostics.log_level.gen.ipp"
#include "Logging/LogMacros.h"

// WARNING -------------------------------------------------------------------------
// - this category is reserved exclusively for user-code-originated logging,
//   eg. to implement verse's `Print` function.
// - it must never be used for Verse-related epic-internal logging;
//   use LogVerseFramework instead.
DEFINE_LOG_CATEGORY_STATIC(LogVerse, Log, All);
// ---------------------------------------------------------------------------------

#if WITH_DEV_AUTOMATION_TESTS
FLogCategoryBase& DiagnosticUtils::GetVersePrintLogCategoryForTests()
{
	return LogVerse;
}
#endif

const UObject* DiagnosticUtils::ResolveVisualLogOwner(const UObject* ContextOwner, const UObject* FallbackOwner)
{
	// The Visual Logger needs a world to record on. Only the object's own world counts: an entity that is not in the scene
	// has none, even when its outer has one. IsSimulating() is not used because, while a component is added at runtime to a
	// simulating entity, it reports the reentrance state (Initializing, AddingToScene) and is false.
	if (ContextOwner == nullptr || ContextOwner->GetWorld() == nullptr)
	{
		return FallbackOwner;
	}
	return ContextOwner;
}

DECLARE_STATS_GROUP(TEXT("Verse Diagnostics"), STATGROUP_VerseDiagnostics, STATCAT_Advanced);

DECLARE_CYCLE_STAT(TEXT("Verse Diagnostic Log Time"), STAT_VerseDiagnosticLogTime, STATGROUP_VerseDiagnostics);
DECLARE_CYCLE_STAT(TEXT("Verse Diagnostic Log Localized Time"), STAT_VerseDiagnosticLogLocalizedTime, STATGROUP_VerseDiagnostics);
DECLARE_CYCLE_STAT(TEXT("Verse Diagnostic Log Time Commit Engine Log"), STAT_VerseDiagnosticLogTime_CommitEngineLog, STATGROUP_VerseDiagnostics);
DECLARE_CYCLE_STAT(TEXT("Verse Diagnostic Log Time Commit Diagnostic"), STAT_VerseDiagnosticLogTime_CommitDiagnostic, STATGROUP_VerseDiagnostics);

DECLARE_CYCLE_STAT(TEXT("Verse Diagnostic Log Screen Time"), STAT_VerseDiagnosticLogScreenTime, STATGROUP_VerseDiagnostics);
DECLARE_CYCLE_STAT(TEXT("Verse Diagnostic Log Localized Screen Time"), STAT_VerseDiagnosticLogLocalizedScreenTime, STATGROUP_VerseDiagnostics);
DECLARE_CYCLE_STAT(TEXT("Verse Diagnostic Log Screen Time Commit"), STAT_VerseDiagnosticLogScreenTime_Commit, STATGROUP_VerseDiagnostics);
DECLARE_CYCLE_STAT(TEXT("Verse Diagnostic Log Screen Time Error"), STAT_VerseDiagnosticLogScreenTime_Error, STATGROUP_VerseDiagnostics);
DECLARE_CYCLE_STAT(TEXT("Verse Diagnostic Log Screen Time Remote Commit"), STAT_VerseDiagnosticLogRemoteScreenTime_Commit, STATGROUP_VerseDiagnostics);

static int32 bDiagnosticsUseVerseCallstack = 1;
static FAutoConsoleVariableRef CVarUseVerseCallstack(TEXT("Verse.Diagnostics.UseVerseCallstack"), bDiagnosticsUseVerseCallstack, TEXT("Use the verse callstack in verse diagnostics logging."));

static int32 bDiagnosticsUseVLOG = 0;
static FAutoConsoleVariableRef CVarUseVLOG(TEXT("Verse.Diagnostics.UseVLOG"), bDiagnosticsUseVLOG, TEXT("Use UE_VLOG_UELOGF instead of regular UE_LOGF in verse diagnostics logging to support recording and remote debugging."));

namespace verse
{
	namespace Diagnostics::Utils
	{
		// Native-only, private utility methods.
		namespace
		{
			const int32 MaxLogLineSize = 2048;		// Absolute max length of the log line
			const int32 InitialLogLineSize = 512;	// Initial size for builders to avoid using too much stack space (is this important???)
			using FLogLineBuilder = TStringBuilderWithBuffer<TCHAR, InitialLogLineSize>;
			const FString RolledBackPrefix(TEXT("(Rolling Back) "));

			FStringView TruncateView(FStringView Results)
			{
				if (Results.Len() >= MaxLogLineSize)
				{
					Results.LeftInline(MaxLogLineSize - 1);
				}
				return Results;
			}

			FStringView FormatLogEntry(FStringBuilderBase& Builder, FStringView ChannelName, FStringView Message)
			{
				if (ChannelName.Len() > 0)
				{
					Builder.Append(ChannelName).Append(TEXT(": ")).Append(Message);
					return TruncateView(Builder.ToView());
				}
				else
				{
					return TruncateView(Message);
				}
			}

			EScriptDiagnosticMessageType::Type GetMessageType(Elog_level vLogLevel)
			{
				EScriptDiagnosticMessageType::Type MessageType = EScriptDiagnosticMessageType::Type::Normal;

				switch (vLogLevel)
				{
				case Elog_level::Debug:
					MessageType = EScriptDiagnosticMessageType::Type::Debug;
					break;
				case Elog_level::Verbose:
					MessageType = EScriptDiagnosticMessageType::Type::Verbose;
					break;
				case Elog_level::Normal:
					MessageType = EScriptDiagnosticMessageType::Type::Normal;
					break;
				case Elog_level::Warning:
					MessageType = EScriptDiagnosticMessageType::Type::Warning;
					break;
				case Elog_level::Error:
					MessageType = EScriptDiagnosticMessageType::Type::Error;
					break;
				}

				return MessageType;
			}
			
			// Read once at module startup; a config read during a Verse call can reload an idle-unloaded branch and stall the call.
			double PrintStringDefaultDuration = 2.0;

			double GetActualDuration(double Duration)
			{
				// If the duration is negative, use the default configuration value.
				if (Duration < 0.0)
				{
					Duration = PrintStringDefaultDuration;
				}
				return Duration;
			}

			TSharedPtr<bool> CreateRollbackFlag()
			{
				// When AutoRTFM is active, we want to display the output from Print calls even when the transaction
				// is aborted. This is non-trivial because aborting typically destroys all evidence. We can't use an
				// OnAbort handler to do the print directly, because abort handlers run in the open, and it breaks
				// memory validation to do complex work in the OnAbort handler of an inner transaction nest.
				//
				// Our actual approach is as follows: we allocate memory to hold a boolean "rolled back" flag for each
				// printed line. We then register a simple OnAbort handler which updates that flag to true, indicating
				// that a rollback occurred. We issue all printouts at the very end of the transaction, via a per-line
				// OnComplete handler, and the boolean is used to determine whether or not to prefix the line with
				// "(Rolling Back)".
				//
				// If AutoRTFM is off, none of this applies, and we just return null here.

				TSharedPtr<bool> RollbackFlag;

				if (AutoRTFM::IsClosed())
				{
					// We must allocate a flag on the heap, in the open. If we allocated this from the closed,
					// and the transaction were to be aborted, it would be destroyed before OnComplete is reached.
					AutoRTFM::Open([&RollbackFlag]
					{
						RollbackFlag = MakeShared<bool>(false);
					});
					// If the transaction is aborted, we will know to mark this log line as "Rolled Back" because
					// the flag has been set.
					AutoRTFM::OnAbort([RollbackFlag]
					{
						*RollbackFlag = true;
					});
				}

				return RollbackFlag;
			}

			FScriptDiagnosticSourceLocation ComputeSourceLocation()
			{
				FScriptDiagnosticSourceLocation SourceLocation;
				if (bDiagnosticsUseVerseCallstack)
				{
					::Verse::GetCallstack([&SourceLocation](FSolMethodDiagnosticLocus&& Entry)
						{
							// Skip past any diagnostic module helper methods
							if (Entry.FunctionName.StartsWith(TEXT("(/UnrealEngine.com/Temporary/Diagnostics")))
							{
								return ::Verse::EAddDiagnosticResult::Skipped;
							}
							SourceLocation.FilePath = MoveTemp(Entry.Location.FilePath);
							SourceLocation.RowSpan = Entry.Location.RowSpan;
							SourceLocation.ColSpan = Entry.Location.ColSpan;
							return ::Verse::EAddDiagnosticResult::Terminate;
						}, ::Verse::ECallstackOptions::TruncateStack);
				}
				return SourceLocation;
			}

			void AddToTransactionWorklist(TFunction<void(bool bRollbackPrefix)> LoggingFn, TSharedPtr<bool> RollbackFlag)
			{
				if (AutoRTFM::IsClosed())
				{
					// When AutoRTFM is enabled, logs are always printed in regular execution order.
					// Transaction retries are meant to be invisible to the user, and so logs from a retried transaction 
					// are skipped entirely.
					check(RollbackFlag);
					AutoRTFM::OnComplete([LoggingFn = MoveTemp(LoggingFn), RollbackFlag = MoveTemp(RollbackFlag)]() mutable
					{
						LoggingFn(*RollbackFlag);
					});
				}
				else
				{
					// When AutoRTFM is disabled, rolled-back logs are printed in reverse order. A program like this:
					// 
					//     if:
					//         Log("Hi")
					//         Log("Bye")
					//         1 = 2
					// 
					// will result in these logs:
					//
					//     (Rolling Back) Bye
					//     (Rolling Back) Hi

					::Verse::Stm::OnCommit([LoggingFn]() mutable
					{
						LoggingFn(/*bRollbackPrefix=*/ false);
					});
					::Verse::Stm::OnRollback([LoggingFn = MoveTemp(LoggingFn)]() mutable
					{
						LoggingFn(/*bRollbackPrefix=*/ true);
					});
				}
			}

			void LogToScreenCommonImpl(FStringView ChannelName, TSharedPtr<bool> RollbackFlag, FStringView Message, color const& Color, double Duration)
			{
				if (GAreScreenMessagesEnabled)
				{
					FLogLineBuilder Builder;
					FStringView FormattedView = FormatLogEntry(Builder, ChannelName, Message);

					Duration = GetActualDuration(Duration);

					auto LogToScreenFn = [Duration, Color, Message = FString(FormattedView)](bool bRollbackPrefix) mutable
					{
						SCOPE_CYCLE_COUNTER(STAT_VerseDiagnosticLogScreenTime_Commit);
						if (bRollbackPrefix)
						{
							Message = RolledBackPrefix + Message;
						}
						check(GEngine);
						GEngine->AddOnScreenDebugMessage((uint64)-1, Duration, verse::Colors::ToFColor(Color), Message);
					};

					AddToTransactionWorklist(MoveTemp(LogToScreenFn), MoveTemp(RollbackFlag));
				}
				else
				{
					SCOPE_CYCLE_COUNTER(STAT_VerseDiagnosticLogScreenTime_Error);
					UE_LOGF(LogVerse, VeryVerbose, "Cannot print to screen because screen messages disabled. Reason: CoreGlobals::GAreScreenMessagesEnabled is set to false.");
				}
			}

			void LogToScreen(Elog_level vLogLevel, FStringView ChannelName, TSharedPtr<bool> RollbackFlag, FStringView Message, color const& Color, double Duration)
			{
				SCOPE_CYCLE_COUNTER(STAT_VerseDiagnosticLogScreenTime);
				// Make sure all log messages get reported.

				// TODO: Only enable verse logging when in developer mode
				// If server send the message to the active editor client
				if (FScriptScreenLogMessage::MessageDelegate.IsBound())
				{
					EScriptDiagnosticMessageType::Type MessageType = GetMessageType(vLogLevel);
					FScriptDiagnosticSourceLocation SourceLocation = ComputeSourceLocation();

					auto LogToScreenFn = [MessageType, ChannelName = FString(ChannelName), Message = FString(Message), SourceLocation, Duration, Color](bool bRollbackPrefix) mutable
					{
						SCOPE_CYCLE_COUNTER(STAT_VerseDiagnosticLogRemoteScreenTime_Commit);
						if (bRollbackPrefix)
						{
							Message = RolledBackPrefix + Message;
						}
						FScriptScreenLogMessage LogMessage(
							MessageType, 
							ChannelName, 
							FText::FromString(Message), 
							SourceLocation, 
							Duration, 
							verse::Colors::ToFColor(Color));
						FScriptScreenLogMessage::MessageDelegate.Broadcast(LogMessage);
					};

					AddToTransactionWorklist(MoveTemp(LogToScreenFn), RollbackFlag);
				}

				LogToScreenCommonImpl(ChannelName, RollbackFlag, Message, Color, Duration);
			}

			void LogToScreen(FLocalizableMessage const& Message, TSharedPtr<bool> RollbackFlag, const FText& MessageLocalized, color const& Color, double Duration, const UObject* WorldContext)
			{
				SCOPE_CYCLE_COUNTER(STAT_VerseDiagnosticLogLocalizedScreenTime);

				if (FScriptScreenLogMessageWithLocalization::MessageDelegate.IsBound())
				{
					FScriptDiagnosticSourceLocation SourceLocation = ComputeSourceLocation();
					FScriptScreenLogMessageWithLocalization LogMessage(Message, SourceLocation, Duration, verse::Colors::ToFColor(Color));

					auto LogToScreenFn = [LogMessage = MoveTemp(LogMessage)](bool bRollbackPrefix) mutable
					{
						SCOPE_CYCLE_COUNTER(STAT_VerseDiagnosticLogRemoteScreenTime_Commit);
						if (bRollbackPrefix)
						{
							LogMessage.Prefix = RolledBackPrefix;
						}
						FScriptScreenLogMessageWithLocalization::MessageDelegate.Broadcast(LogMessage);
					};

					AddToTransactionWorklist(MoveTemp(LogToScreenFn), RollbackFlag);
				}

				LogToScreenCommonImpl(/*ChannelName=*/ FString(), RollbackFlag, MessageLocalized.ToString(), Color, Duration);
			}

			FText CreateTruncatedMessageText(FString const& MessageString, int32 const MaxMessageLength, FStringView const& TruncatedSuffix)
			{
				if (MaxMessageLength >= 0 && MessageString.Len() > MaxMessageLength)
				{
					return FText::FromString(MessageString.Left(MaxMessageLength - TruncatedSuffix.Len()) + TruncatedSuffix);
				}

				return FText::FromString(MessageString);
			}

			void Log(Elog_level vLogLevel, FStringView ChannelName, TSharedPtr<bool> RollbackFlag, FStringView Message, const UObject* WorldContext, const UObject* ExplicitLogOwner = nullptr)
			{
				SCOPE_CYCLE_COUNTER(STAT_VerseDiagnosticLogTime);

				FLogLineBuilder Builder;
				FStringView FormattedView = FormatLogEntry(Builder, ChannelName, Message);

				auto VerseUELogFn = [vLogLevel, Message = FString(FormattedView), WeakWorldContext = TWeakObjectPtr(WorldContext), WeakExplicitLogOwner = TWeakObjectPtr(ExplicitLogOwner)](bool bRollbackPrefix) mutable
				{
					SCOPE_CYCLE_COUNTER(STAT_VerseDiagnosticLogTime_CommitEngineLog);
					#define DIAGNOSTICS_UELOGF(LogOwner, CategoryName, Verbosity, Format, ...)\
						{\
							if (bDiagnosticsUseVLOG && LogOwner != nullptr)\
							{\
								UE_VLOG_UELOGF(LogOwner, CategoryName, Verbosity, Format, ##__VA_ARGS__)\
							}\
							else\
							{\
								UE_LOGF(CategoryName, Verbosity, Format, ##__VA_ARGS__);\
							}\
						}

					const TCHAR* Prefix = bRollbackPrefix ? *RolledBackPrefix : TEXT("");
					const UObject* LogOwner = DiagnosticUtils::ResolveVisualLogOwner(WeakExplicitLogOwner.Get(), WeakWorldContext.Get());
					switch (vLogLevel)
					{
						case Elog_level::Debug:
							DIAGNOSTICS_UELOGF(LogOwner, LogVerse, VeryVerbose, "%ls%ls", Prefix, *Message);
							break;
						case Elog_level::Verbose:
							DIAGNOSTICS_UELOGF(LogOwner, LogVerse, Verbose, "%ls%ls", Prefix, *Message);
							break;
						case Elog_level::Normal:
							DIAGNOSTICS_UELOGF(LogOwner, LogVerse, Log, "%ls%ls", Prefix, *Message);
							break;
						case Elog_level::Warning:
							DIAGNOSTICS_UELOGF(LogOwner, LogVerse, Warning, "%ls%ls", Prefix, *Message);
							break;
						case Elog_level::Error:
							DIAGNOSTICS_UELOGF(LogOwner, LogVerse, Error, "%ls%ls", Prefix, *Message);
							break;
					}
					#undef DIAGNOSTICS_UELOGF
				};

				AddToTransactionWorklist(MoveTemp(VerseUELogFn), RollbackFlag);

				// TODO: Only enable verse logging when in developer mode
				// If server send the message to the active editor client
				if (FScriptDiagnosticMessage::MessageDelegate.IsBound())
				{
					EScriptDiagnosticMessageType::Type MessageType = GetMessageType(vLogLevel);
					
					FScriptDiagnosticSourceLocation SourceLocation = ComputeSourceLocation();

					auto BroadcastLogMessageFn = [MessageType, ChannelName = FString(ChannelName), Message = FString(Message), SourceLocation](bool bRollbackPrefix)
					{
						constexpr int MaxMessageLength = 1024 * 16; // A large-but-sane size. Must be small enough to eventually fit through the configured networking parameters.
						constexpr TCHAR const* TruncatedSuffix = TEXT("...(truncated)");

						SCOPE_CYCLE_COUNTER(STAT_VerseDiagnosticLogTime_CommitDiagnostic);
						FString FinishedMessage = bRollbackPrefix ? RolledBackPrefix + Message : Message;
						FScriptDiagnosticMessage LogMessage(
							MessageType,
							ChannelName,
							CreateTruncatedMessageText(FinishedMessage, MaxMessageLength, FStringView(TruncatedSuffix)),
							SourceLocation);
						FScriptDiagnosticMessage::MessageDelegate.Broadcast(LogMessage);
					};

					AddToTransactionWorklist(MoveTemp(BroadcastLogMessageFn), MoveTemp(RollbackFlag));
				}
			}

			void LogCallstack(Elog_level vLogLevel, FStringView ChannelName)
			{
				constexpr ::Verse::ECallstackOptions CallstackOptions =
					::Verse::ECallstackOptions::TruncateStack | ::Verse::ECallstackOptions::UseRelativeSourcePaths;
#if NO_LOGGING
				static const FString LinePrefix = TEXT("LogVerse:");
#else			// Using the log directly in case the name changes, it will be a compile error
				static const FString LinePrefix = LogVerse.GetCategoryName().ToString() + ':';
#endif
				TStringBuilder<256> MessageBuilder;
				const bool Result = ::Verse::FormatCallstack(
					MessageBuilder, CallstackOptions, LinePrefix);

				if (Result)
				{
					Log(vLogLevel, ChannelName, CreateRollbackFlag(), FStringView(MessageBuilder), /*WorldContext*/nullptr);
				}
			}

			void GetSafeChannelName(FNameBuilder& Builder, const TVal<verse::subtype<verse::log_channel>>& Channel)
			{
				UClass* ChannelClass = !Channel->IsNullUnsafeDoNotUse() ? Channel->AsUEClassChecked() : nullptr;
				if (ChannelClass != nullptr)
				{
					ChannelClass->GetFName().AppendString(Builder);
				}
				else
				{
					Builder.Append(TEXT("None"));
				}
			}

		} // namespace

	} // namespace Diagnostics::Utils

	void log::PrivatePrintWithContextImpl(verse::string const& Message, Elog_level Level, TOptional<FVerseValue> const& ContextObject)
	{
		PrintInternal(Message, Level, ContextObject.IsSet() ? ContextObject.GetValue().ExtractUObject() : nullptr);
	}

	void log::PrintInternal(verse::string const& Message, Elog_level Level, const UObject* ExplicitLogOwner)
	{
		// Since printing can be relatively slow, printing in a loop can cause the hang timer to trip long before the BPVM execution limit does.
		// To mitigate this, poll the execution time during logging to try to raise a runtime error due to execution time before the BPVM execution time limit trips.
		if (!FContentScopeGuard::EnforceExecutionTimeForActiveContentScope())
		{
			return;
		}

		Diagnostics::Utils::FLogLineBuilder MessageBuilder;
		if (VersePredicts().IsRunningInClientPredictsContext())
		{
			MessageBuilder.Append(TEXT("<predicts> "));
		}
		MessageBuilder.Append(Message);
		TSharedPtr<bool> RollbackFlag = verse::Diagnostics::Utils::CreateRollbackFlag();

		// The scope world context is read now: the content scope may no longer be active when the transaction completes.
		const UObject* ScopeWorldContext = FContentScopeGuard::IsActive() ? FContentScopeGuard::GetActiveScope().Get().GetWorldContext() : nullptr;
		FNameBuilder ChannelName;
		Diagnostics::Utils::GetSafeChannelName(ChannelName, Channel);
		Diagnostics::Utils::Log(Level, ChannelName, RollbackFlag, MessageBuilder, ScopeWorldContext, ExplicitLogOwner);

		if (Duration > 0.0)
		{
			Diagnostics::Utils::LogToScreen(Level, ChannelName, RollbackFlag, MessageBuilder, Color, Duration);
		}
	}

	void log::PrintCallStack(TOptional<Elog_level> const& OptionalLevel)
	{
		Elog_level Level = OptionalLevel ? *OptionalLevel : *DefaultLevel;
		FNameBuilder ChannelName;
		Diagnostics::Utils::GetSafeChannelName(ChannelName, Channel);
		Diagnostics::Utils::LogCallstack(Level, ChannelName);
	}
} // namespace verse

namespace DiagnosticUtils
{
	void CachePrintStringDefaultDuration()
	{
		if (GConfig)
		{
			GConfig->GetDouble(TEXT("Kismet"), TEXT("PrintStringDuration"), verse::Diagnostics::Utils::PrintStringDefaultDuration, GEngineIni);
		}
	}

	void Print(verse::string const& Message, TOptional<double> const& Duration, TOptional<verse::color> const& Color)
	{
		verse::Diagnostics::Utils::FLogLineBuilder MessageBuilder;

		if (VersePredicts().IsRunningInClientPredictsContext())
		{
			MessageBuilder.Append(TEXT("<predicts> "));
		}

		MessageBuilder.Append(Message);
		const Elog_level Level = Elog_level::Normal;
		const FStringView Channel = FStringView{};
		const verse::color ActualColor = Color.Get(verse::color{ 1.0, 1.0, 1.0 });
		TSharedPtr<bool> RollbackFlag = verse::Diagnostics::Utils::CreateRollbackFlag();
		double ActualDuration = verse::Diagnostics::Utils::GetActualDuration(Duration.Get(-1.0));

		const UObject* WorldContext = verse::FContentScopeGuard::IsActive() ? verse::FContentScopeGuard::GetActiveScope().Get().GetWorldContext() : nullptr;
		verse::Diagnostics::Utils::Log(Level, Channel, RollbackFlag, MessageBuilder, WorldContext);
		verse::Diagnostics::Utils::LogToScreen(Level, Channel, RollbackFlag, MessageBuilder, ActualColor, ActualDuration);
	}

	void Print(TNonNullPtr<verse::message> Message, TOptional<double> const& Duration, TOptional<verse::color> const& Color, const UObject* WorldContext)
	{
		IVerseModule& VerseModule = IVerseModule::Get();
		FLocalizableMessage LocMessage = VerseModule.GetLocalizationProcessor().ToLocalizableMessage(Message, WorldContext);
		const verse::color ActualColor = Color.Get(verse::color{ 1.0, 1.0, 1.0 });
		FLocalizationContext LocContext(WorldContext);
		FLocalizableMessageProcessor& Processor = ILocalizableMessageModule::Get().GetLocalizableMessageProcessor();
		FText MessageLocalized = Processor.Localize(LocMessage, LocContext);

		if (VersePredicts().IsRunningInClientPredictsContext())
		{
			MessageLocalized = FText::Format(INVTEXT("<predicts> {0}"), MessageLocalized);
		}

		TSharedPtr<bool> RollbackFlag = verse::Diagnostics::Utils::CreateRollbackFlag();
		double ActualDuration = verse::Diagnostics::Utils::GetActualDuration(Duration.Get(-1.0));

		verse::Diagnostics::Utils::Log(Elog_level::Normal, /*ChannelName=*/ FString(), RollbackFlag, MessageLocalized.ToString(), WorldContext);
		verse::Diagnostics::Utils::LogToScreen(LocMessage, RollbackFlag, MessageLocalized, ActualColor, ActualDuration, WorldContext);
	}
}
