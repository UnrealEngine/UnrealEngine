// Copyright Epic Games, Inc. All Rights Reserved.

#include "UbaHordeAgent.h"
#include "UbaHordeConfig.h"

#include "Misc/Paths.h"
#include "HAL/FileManager.h"
#include "HAL/PlatformTime.h"
#include "Compute/AgentMessage.h"
#include "Compute/ComputeSocket.h"
#include "Compute/ComputeTransport.h"
#include "UbaHordeComputeTransport.h"
#include "UbaHordeComputeTransportAES.h"

DEFINE_LOG_CATEGORY(LogUbaHordeAgent);

FUbaHordeAgent::FUbaHordeAgent(const FHordeRemoteMachineInfo& InMachineInfo, FEvent* ConnectCancelEvent)
	: bIsValid(false)
	, bHasErrors(false)
	, MachineInfo(InMachineInfo)
{
	// Create the compute transport object and directly send over the nonce.
	TUniquePtr<FComputeTransport> ComputeTransport = MakeUnique<FUbaHordeComputeTransport>(MachineInfo, bHasErrors, ConnectCancelEvent);
	if (!ComputeTransport->IsValid())
	{
		return;
	}

	// Send initial nonce to establish connection
	if (!ComputeTransport->SendMessage(MachineInfo.Nonce, sizeof(MachineInfo.Nonce)))
	{
		return;
	}

	// If encryption protocol is requested, wrap initial transport layer around an encryption layer *after* initial nonce was sent unencrypted
	if (InMachineInfo.Encryption == EUbaHordeEncryption::AES)
	{
		ComputeTransport = MakeUnique<FUbaHordeComputeTransportAES>(MachineInfo, MoveTemp(ComputeTransport));
		if (!ComputeTransport->IsValid())
		{
			return;
		}
	}

	// Create the compute socket and initialize a compute channel with the recv/send buffers.
	// This will allow us to create the agent channel object which will allow us to communicate
	// with the agent directly.
	HordeComputeSocket = CreateComputeSocket(MoveTemp(ComputeTransport), EComputeSocketEndpoint::Remote);

	// Chunk sizing must match what the Horde agent allocates for the corresponding channel
	// (RunAsync on channel 0 and Fork() on channel 100 both pass 4 MB to PooledBuffer,
	// which splits into 2 chunks). If the local chunks are smaller, an inbound frame from the
	// agent can exceed the local ChunkLength and trip the assertion in ComputeBuffer::WaitToWrite.
	// Keep this in sync with the Fork() call in BeginCommunication().
	const int AgentBufferSize = 4 * 1024 * 1024;

	auto MakeChannelBuffer = [AgentBufferSize](FComputeBuffer& OutBuffer) -> bool
		{
			FComputeBuffer::FParams Params;
			Params.Anonymous = true; // There is no point wasting resources creating named events and file mappings if we use sockets for transport
			Params.NumChunks = 2;
			Params.ChunkLength = AgentBufferSize / Params.NumChunks;
			return OutBuffer.CreateNew(Params);
		};

	FComputeBuffer RecvBuffer0, SendBuffer0, RecvBuffer1, SendBuffer1;
	if (!MakeChannelBuffer(RecvBuffer0) || !MakeChannelBuffer(SendBuffer0) ||
		!MakeChannelBuffer(RecvBuffer1) || !MakeChannelBuffer(SendBuffer1))
	{
		return;
	}

	TSharedPtr<FComputeChannel> ComputeChannel = HordeComputeSocket->CreateChannel(0, MoveTemp(RecvBuffer0), MoveTemp(SendBuffer0));
	TSharedPtr<FComputeChannel> SecondComputeChannel = HordeComputeSocket->CreateChannel(100, MoveTemp(RecvBuffer1), MoveTemp(SendBuffer1));

	if (!ComputeChannel.IsValid() || !SecondComputeChannel.IsValid())
	{
		return;
	}

	// Now this is what is going to handle the ComputeChannel.
	AgentChannel = MakeUnique<FAgentMessageChannel>(MoveTemp(ComputeChannel));
	ChildChannel = MakeUnique<FAgentMessageChannel>(MoveTemp(SecondComputeChannel));

	bIsValid = true;
}

FUbaHordeAgent::~FUbaHordeAgent()
{
	// Join the transport threads while bHasErrors, which the transport borrows,
	// is still alive. Channel destruction precedes socket destruction as before.
	ChildChannel.Reset();
	AgentChannel.Reset();
	HordeComputeSocket.Reset();
}

bool FUbaHordeAgent::BeginCommunication()
{
	ensure(bIsValid);

	// Now start the communication. From now, we can send and receive stuff.
	HordeComputeSocket->StartCommunication();

	// Let's try to read the response from the server. It should be an Attach message.
	EAgentMessageType Type = AgentChannel->ReadResponse(5000);
	UE_LOGF(LogUbaHordeAgent, Verbose, "Got a response from the server: Type=0x%08X", (int)Type);

	if (Type == EAgentMessageType::None) // Timed out
	{
		return false;
	}

	if (!ensure(Type == EAgentMessageType::Attach))
	{
		return false;
	}

	/* Fork communication channel to split communication between a main and child channels. */
	AgentChannel->Fork(100, 4 * 1024 * 1024); // Keep in sync with AgentBufferSize in the ctor.

	Type = ChildChannel->ReadResponse(5000);

	if (Type == EAgentMessageType::None) // Timed out
	{
		return false;
	}

	if (!ensure(Type == EAgentMessageType::Attach))
	{
		return false;
	}

	return true;
}

bool FUbaHordeAgent::UploadBinaries(const FString& BundleDirectory, const char* BundleLocator, FEvent* CancelEvent)
{
	// Prepare for giving the remote machine work.
	// 1) Send binaries to remote machine.
	// 2) Request to start executing UbaAgent.exe.
	// 3) From there, it's a simple matter of sending work over through UBA.
	ChildChannel->UploadFiles("", BundleLocator);

	// Owned so the readers close on every exit path; leaked handles block deleting the working directory.
	TMap<FString, TUniquePtr<FArchive>> BlobFiles;

	auto FindOrAddBlobFile = [&BlobFiles, &BundleDirectory](const AgentMessage::FBlobRequest& BlobRequest) -> FArchive*
		{
			const FString Locator = FString::ConstructFromPtrSize(BlobRequest.Locator.GetData(), BlobRequest.Locator.Len());

			if (Locator.IsEmpty())
			{
				UE_LOGF(LogUbaHordeAgent, Error, "Cannot upload binaries to Horde agent with empty locator");
				return nullptr;
			}

			if (TUniquePtr<FArchive>* ArchiveElem = BlobFiles.Find(Locator))
			{
				return ArchiveElem->Get();
			}
			else
			{
				FString Path = FPaths::Combine(BundleDirectory, Locator);
				Path.Append(TEXT(".blob"));

				if (TUniquePtr<FArchive> Archive{ IFileManager::Get().CreateFileReader(*Path) })
				{
					FArchive* Result = Archive.Get();
					BlobFiles.Add(Locator, MoveTemp(Archive));
					return Result;
				}
				else
				{
					UE_LOGF(LogUbaHordeAgent, Error, "Cannot read blob file for Horde agent upload: %ls", *Path);
					return nullptr;
				}
			}
		};

	EAgentMessageType Type = EAgentMessageType::None;

	constexpr int kReadResponseTimeoutMS = 1000;

	for (;;)
	{
		// Try to read channel response and check for cancel event periodically
		bool bTimedOut = false;
		Type = ChildChannel->ReadResponse(kReadResponseTimeoutMS, &bTimedOut);
		if (Type != EAgentMessageType::ReadBlob)
		{
			if (bTimedOut)
			{
				// If the cancel event was triggered, stop waiting for channel messages
				if (CancelEvent != nullptr && CancelEvent->Wait(0))
				{
					UE_LOGF(LogUbaHordeAgent, Log, "Uploading UBA agent binaries has been canceled");
					return false;
				}
				continue;
			}
			else
			{
				// End of stream reached
				break;
			}
		}

		AgentMessage::FBlobRequest BlobRequest;
		ChildChannel->ReadBlobRequest(BlobRequest);

		TArray<UTF8CHAR> LocatorData(BlobRequest.Locator.GetData(), BlobRequest.Locator.Len());
		LocatorData.Add(UTF8CHAR('\0'));
		UE_LOGF(LogUbaHordeAgent, Verbose, "Response [ReadBlob]: Locator=%s, Offset=%d, Length=%d", LocatorData.GetData(), BlobRequest.Offset, BlobRequest.Length);

		FArchive* Archive = FindOrAddBlobFile(BlobRequest);
		if (Archive == nullptr)
		{
			return false;
		}

		Archive->Seek(BlobRequest.Offset);

		TArray<uint8> SerializedBytes;
		SerializedBytes.SetNum(int(Archive->TotalSize() - BlobRequest.Offset));
		Archive->Serialize(SerializedBytes.GetData(), SerializedBytes.Num());

		// Send the blob data.
		ChildChannel->Blob((unsigned char*)SerializedBytes.GetData(), SerializedBytes.Num());
	}

	// In case the agent upload was successful, WriteFilesResponse must have been the last received response.
	// Otherwise, the remote machine might have abruptly shutdown, which can happen quite frequently on certain cloud services.
	const bool bSuccess = (Type == EAgentMessageType::WriteFilesResponse);

	return bSuccess;
}

void FUbaHordeAgent::Execute(const char* Exe, const char* const * Args, size_t NumArgs, const char* WorkingDir, const char* const * EnvVars, size_t NumEnvVars, bool bUseWine)
{
	ChildChannel->Execute(Exe, Args, NumArgs, WorkingDir, EnvVars, NumEnvVars, bUseWine ? EExecuteProcessFlags::UseWine : EExecuteProcessFlags::None);
}

void FUbaHordeAgent::CloseConnection()
{
	// These can be null when the compute transport object was not valid in the constructor
	if (ChildChannel)
	{
		ChildChannel->Close();
	}
	if (AgentChannel)
	{
		AgentChannel->Close();
	}
}

void FUbaHordeAgent::Cancel()
{
	bHasErrors = true;
	if (HordeComputeSocket)
	{
		// Cancel both transport I/O and waits for receive-buffer space.
		HordeComputeSocket->Cancel();
	}
	if (ChildChannel)
	{
		ChildChannel->Cancel();
	}
	if (AgentChannel)
	{
		AgentChannel->Cancel();
	}
}

bool FUbaHordeAgent::IsValid()
{
	return bIsValid && !bHasErrors;
}

void FUbaHordeAgent::Poll(bool LogReports, FString* OutResponseText)
{
	EAgentMessageType Type = EAgentMessageType::None;
	constexpr int32 ReadresponseTimeoutMS = 100;
	constexpr double OutputReturnSeconds = 0.1;
	const double StartSeconds = FPlatformTime::Seconds();
	while ((Type = ChildChannel->ReadResponse(ReadresponseTimeoutMS)) != EAgentMessageType::None)
	{
		switch (Type)
		{
		case EAgentMessageType::ExecuteOutput:
		{
			const int32 ResponseSize = (int32)ChildChannel->GetResponseSize();
			const ANSICHAR* ResponseDataRaw = reinterpret_cast<const ANSICHAR*>(ChildChannel->GetResponseData());
			if (LogReports && ResponseSize > 0)
			{
				// Convert raw buffer to dynamic array for modification
				TArray<ANSICHAR> ResponseData(ResponseDataRaw, ResponseSize);

				// Remove trailing newline characters and add NUL-terminator
				while (ResponseData.Num() > 0 && (ResponseData.Last() == '\n' || ResponseData.Last() == '\r'))
				{
					ResponseData.Pop(EAllowShrinking::No);
				}
				ResponseData.Add('\0');

				// Report output to log
				auto ResponseString = StringCast<TCHAR>(ResponseData.GetData());
				if (ResponseString.Length() > 0)
				{
					UE_LOGF(LogUbaHordeAgent, Log, "Response [ExecuteOutput]: %ls", ResponseString.Get());
				}
			}

			if (OutResponseText && ResponseSize > 0)
			{
				// Unchanged, newlines included: output arrives in chunks that need not end on a line, so the caller reassembles lines
				OutResponseText->Append(FString::ConstructFromPtrSize(ResponseDataRaw, ResponseSize));

				// Hand output back promptly: never keep the caller much longer than this on a busy agent
				if (FPlatformTime::Seconds() - StartSeconds >= OutputReturnSeconds)
				{
					return;
				}
			}
		}
		break;

		case EAgentMessageType::ExecuteResult:
		{
			if (ChildChannel->GetResponseSize() == sizeof(int32))
			{
				if (LogReports)
				{
					const int32* ResponseData = reinterpret_cast<const int32*>(ChildChannel->GetResponseData());
					const int32 ExecuteExitCode = ResponseData[0];
					UE_LOGF(LogUbaHorde, Log, "Response [ExecuteResult]: ExitCode=%d", ExecuteExitCode);
				}
				bIsValid = false;
			}
		}
		break;

		case EAgentMessageType::Exception:
		{
			AgentMessage::FException Ex;
			ChildChannel->ReadException(Ex);
			UE_LOGF(LogUbaHorde, Log, "EXCEPTION Message: %.*s", Ex.Message.Len(), Ex.Message.GetData());
			UE_LOGF(LogUbaHorde, Log, "EXCEPTION Description: %.*s", Ex.Description.Len(), Ex.Description.GetData());
		}
		break;

		default:
		{
			// Ignore other messages here, we are only interested in the ExecuteOutput to forward reports from the remote agents to the calling process
		}
		break;
		}
	}
}
