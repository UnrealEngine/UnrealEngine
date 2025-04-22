// Copyright Epic Games, Inc. All Rights Reserved.

#include "VideoExample3Subject.h"



FVideoExample3Subject::FVideoExample3Subject(ILiveLinkClient* InLiveLinkClient, const FGuid& InSourceGuid, const FName& InSubjectName, UMetaHumanVideoBaseLiveLinkSubjectSettings* InSettings, FSocket* InSocket) : FMetaHumanVideoBaseLiveLinkSubject(InLiveLinkClient, InSourceGuid, InSubjectName, InSettings)
{
	Socket = InSocket;
}

void FVideoExample3Subject::MediaSamplerMain()
{
	if (!Socket) // A null Socket means the subject has been restored from a preset so there is no longer anything to communicate with. Remove subject and exit.
	{
		RemoveSubject();
		return;
	}

	int32 Frame = 0;
	const double Start = FPlatformTime::Seconds();

	while (IsRunning())
	{
		if (Socket->GetConnectionState() == ESocketConnectionState::SCS_Connected)
		{
			uint32 DataSize = 0;
			if (Socket->HasPendingData(DataSize) && DataSize > 0)
			{
				TArray<uint8> Data;
				Data.SetNumZeroed(DataSize);

				int32 BytesRead = 0;
				Socket->Recv(Data.GetData(), Data.Num(), BytesRead);

				// Data received from the client in this trivial example is
				// simply a single byte.
				// If that is 2 then quit by requesting the subject be deleted and
				// exiting the function; else construct an image with a solid random
				// colour to pass to the realtime processing.
				if (Data[0] == 2)
				{ 
					RemoveSubject();
					return;
				}
				else
				{
					FVideoSample VideoSample;

					VideoSample.Width = 1920;
					VideoSample.Height = 1080;
					VideoSample.Data.SetNumUninitialized(VideoSample.Width * VideoSample.Height * 4);

					FTimecode Timecode(1, 0, Frame / 60, Frame % 60, false);
					VideoSample.Time = FQualifiedFrameTime(Timecode, FFrameRate(60, 1));
					VideoSample.TimeSource = ETimeSource::Media;

					uint8* Buffer = VideoSample.Data.GetData();
					const FColor Colour = FColor::MakeRandomColor();

					for (int32 Index = 0; Index < VideoSample.Width * VideoSample.Height; ++Index, Buffer += 4)
					{
						Buffer[0] = Colour.B;
						Buffer[1] = Colour.G;
						Buffer[2] = Colour.R;
						Buffer[3] = 255;
					}

					AddVideoSample(MoveTemp(VideoSample));

					Frame++;
				}
			}
		}
		else
		{
			RemoveSubject();
			return;
		}

		FPlatformProcess::Sleep(0.01);
	}
}



// Sample client code

/*

#define WIN32_LEAN_AND_MEAN

#include <windows.h>
#include <winsock2.h>
#include <ws2tcpip.h>
#include <stdio.h>

// Need to link with these libs
#pragma comment (lib, "Ws2_32.lib")
#pragma comment (lib, "Mswsock.lib")
#pragma comment (lib, "AdvApi32.lib")
#pragma comment (lib, "Winmm.lib")



int main()
{
	WSADATA wsaData;
	SOCKET ConnectSocket = INVALID_SOCKET;
	struct addrinfo* result = NULL;
	struct addrinfo hints;
	int iResult;

	// Initialize Winsock
	iResult = WSAStartup(MAKEWORD(2, 2), &wsaData);
	if (iResult != 0)
	{
		printf("WSAStartup failed with error: %d\n", iResult);
		return 1;
	}

	ZeroMemory(&hints, sizeof(hints));
	hints.ai_family = AF_UNSPEC;
	hints.ai_socktype = SOCK_STREAM;
	hints.ai_protocol = IPPROTO_TCP;

	// Get server address
	iResult = getaddrinfo("127.0.0.1", "5353", &hints, &result);
	if (iResult != 0)
	{
		printf("getaddrinfo failed with error: %d\n", iResult);
		WSACleanup();
		return 1;
	}

	// Attempt to connect to an address until one succeeds
	for (struct addrinfo* ptr = result; ptr; ptr = ptr->ai_next)
	{
		// Create a SOCKET for connecting to server
		ConnectSocket = socket(ptr->ai_family, ptr->ai_socktype, ptr->ai_protocol);
		if (ConnectSocket == INVALID_SOCKET)
		{
			printf("socket failed with error: %ld\n", WSAGetLastError());
			WSACleanup();
			return 1;
		}

		// Connect to server.
		iResult = connect(ConnectSocket, ptr->ai_addr, (int)ptr->ai_addrlen);
		if (iResult == SOCKET_ERROR)
		{
			closesocket(ConnectSocket);
			ConnectSocket = INVALID_SOCKET;
			continue;
		}

		break;
	}

	freeaddrinfo(result);

	if (ConnectSocket == INVALID_SOCKET)
	{
		printf("Unable to connect to server!\n");
		WSACleanup();
		return 1;
	}

	for (char frame = 0; frame < 10; frame++)
	{
		char data[2];

		data[0] = frame == 9 ? 2 : 1;
		data[1] = 0;

		iResult = send(ConnectSocket, data, strlen(data), 0);
		if (iResult == SOCKET_ERROR)
		{
			printf("send failed with error: %d\n", WSAGetLastError());
			closesocket(ConnectSocket);
			WSACleanup();
			return false;
		}

		Sleep(1000);
	}

	// shutdown the connection since no more data will be sent
	iResult = shutdown(ConnectSocket, SD_SEND);
	if (iResult == SOCKET_ERROR)
	{
		printf("shutdown failed with error: %d\n", WSAGetLastError());
		closesocket(ConnectSocket);
		WSACleanup();
		return 1;
	}

	// cleanup
	closesocket(ConnectSocket);
	WSACleanup();

	return 0;
}

*/