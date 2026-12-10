// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "WebTestsServer.h"
#include "Containers/Array.h"
#include "Containers/Map.h"
#include "Containers/UnrealString.h"
#include "IWebSocketClientConnection.h"
#include "Misc/Base64.h"
#include "Misc/Guid.h"
#include "Misc/Optional.h"
#include "WebSocketServerModule.h"

/**
 * Minimal XMPP over WebSocket (RFC 7395) server for the XMPP client tests:
 * SASL PLAIN, resource binding, empty results for any IQ get/set (which includes XMPP pings) and echoing messages back.
 *
 * Each websocket message holds a single element. Only stanzas written by the engine's XMPP client need to be understood,
 * so they are read with plain string searches rather than a full XML parser.
 */

namespace UE::WebTestsServer::Xmpp
{

const TCHAR* const NsFraming = TEXT("urn:ietf:params:xml:ns:xmpp-framing");
const TCHAR* const NsSasl = TEXT("urn:ietf:params:xml:ns:xmpp-sasl");
const TCHAR* const NsBind = TEXT("urn:ietf:params:xml:ns:xmpp-bind");
const TCHAR* const NsStreams = TEXT("http://etherx.jabber.org/streams");
const TCHAR* const NsClient = TEXT("jabber:client");

// Tests pick a scenario through the user name they log in with
const TCHAR* const ScenarioStopRespondingAfterLogin = TEXT("stop_responding_after_login");
const TCHAR* const ScenarioCloseAfterLogin = TEXT("close_after_login");

struct FSession
{
	FString Domain = TEXT("localhost");
	FString User;
	FString Jid;
	bool bAuthenticated = false;
	bool bStoppedResponding = false;
};

/** Keyed by connection, all handlers run on the game thread */
static TMap<const IWebSocketClientConnection*, FSession> Sessions;

static FString EscapeXml(const FString& Text)
{
	return Text.Replace(TEXT("&"), TEXT("&amp;"))
		.Replace(TEXT("<"), TEXT("&lt;"))
		.Replace(TEXT(">"), TEXT("&gt;"))
		.Replace(TEXT("\""), TEXT("&quot;"))
		.Replace(TEXT("'"), TEXT("&apos;"));
}

/** @return the opening tag of the top level element, e.g. <iq type="get" id="1"> */
static FString GetRootTag(const FString& Xml)
{
	const int32 Start = Xml.Find(TEXT("<"));
	const int32 End = Start == INDEX_NONE ? INDEX_NONE : Xml.Find(TEXT(">"), ESearchCase::CaseSensitive, ESearchDir::FromStart, Start);
	return End == INDEX_NONE ? FString() : Xml.Mid(Start, End - Start + 1);
}

/** @return the name of the top level element without namespace prefix */
static FString GetRootName(const FString& Xml)
{
	const FString Tag = GetRootTag(Xml);
	int32 NameEnd = 1;
	while (NameEnd < Tag.Len() && !FChar::IsWhitespace(Tag[NameEnd]) && Tag[NameEnd] != TCHAR('/') && Tag[NameEnd] != TCHAR('>'))
	{
		++NameEnd;
	}
	const FString Name = Tag.Mid(1, NameEnd - 1);
	int32 PrefixEnd = INDEX_NONE;
	return Name.FindChar(TCHAR(':'), PrefixEnd) ? Name.Mid(PrefixEnd + 1) : Name;
}

/** @return the raw inner text of the top level element */
static FString GetRootText(const FString& Xml)
{
	const FString Tag = GetRootTag(Xml);
	if (Tag.IsEmpty() || Tag.EndsWith(TEXT("/>")))
	{
		return FString();
	}

	const int32 TextStart = Xml.Find(Tag) + Tag.Len();
	const int32 CloseStart = Xml.Find(TEXT("</"), ESearchCase::CaseSensitive, ESearchDir::FromEnd);
	return CloseStart >= TextStart ? Xml.Mid(TextStart, CloseStart - TextStart) : FString();
}

static FString GetAttribute(const FString& Tag, const TCHAR* Name)
{
	for (const TCHAR* Quote : { TEXT("\""), TEXT("'") })
	{
		const FString Prefix = FString::Printf(TEXT(" %s=%s"), Name, Quote);
		const int32 Start = Tag.Find(Prefix, ESearchCase::CaseSensitive);
		if (Start != INDEX_NONE)
		{
			const int32 ValueStart = Start + Prefix.Len();
			const int32 ValueEnd = Tag.Find(Quote, ESearchCase::CaseSensitive, ESearchDir::FromStart, ValueStart);
			if (ValueEnd != INDEX_NONE)
			{
				return Tag.Mid(ValueStart, ValueEnd - ValueStart);
			}
		}
	}
	return FString();
}

/** @return the raw inner text of the first descendant element with that name, empty for a self-closing one, unset if missing */
static TOptional<FString> GetChildText(const FString& Xml, const TCHAR* Name)
{
	const FString OpenPrefix = FString::Printf(TEXT("<%s"), Name);
	int32 SearchFrom = 1;
	while (true)
	{
		const int32 Start = Xml.Find(OpenPrefix, ESearchCase::CaseSensitive, ESearchDir::FromStart, SearchFrom);
		if (Start == INDEX_NONE)
		{
			return {};
		}

		const int32 AfterName = Start + OpenPrefix.Len();
		const TCHAR NextChar = AfterName < Xml.Len() ? Xml[AfterName] : TCHAR('\0');
		if (NextChar != TCHAR('>') && NextChar != TCHAR('/') && !FChar::IsWhitespace(NextChar))
		{
			// Another element whose name starts with the same characters
			SearchFrom = AfterName;
			continue;
		}

		const int32 TagEnd = Xml.Find(TEXT(">"), ESearchCase::CaseSensitive, ESearchDir::FromStart, AfterName);
		if (TagEnd == INDEX_NONE)
		{
			return {};
		}
		if (Xml[TagEnd - 1] == TCHAR('/'))
		{
			return FString();
		}

		const int32 CloseStart = Xml.Find(FString::Printf(TEXT("</%s>"), Name), ESearchCase::CaseSensitive, ESearchDir::FromStart, TagEnd);
		if (CloseStart == INDEX_NONE)
		{
			return {};
		}
		return Xml.Mid(TagEnd + 1, CloseStart - TagEnd - 1);
	}
}

static void HandleOpen(IWebSocketClientConnection& Connection, FSession& Session, const FString& Xml)
{
	const FString To = GetAttribute(GetRootTag(Xml), TEXT("to"));
	if (!To.IsEmpty())
	{
		Session.Domain = To;
	}

	Connection.SendText(FString::Printf(TEXT("<open xmlns=\"%s\" from=\"%s\" id=\"%s\" version=\"1.0\" xml:lang=\"en\"/>"),
		NsFraming, *EscapeXml(Session.Domain), *FGuid::NewGuid().ToString(EGuidFormats::Digits)));

	// The stream restarts after SASL, the second set of features offers resource binding
	const FString Features = Session.bAuthenticated
		? FString::Printf(TEXT("<bind xmlns=\"%s\"/>"), NsBind)
		: FString::Printf(TEXT("<mechanisms xmlns=\"%s\"><mechanism>PLAIN</mechanism></mechanisms>"), NsSasl);
	Connection.SendText(FString::Printf(TEXT("<stream:features xmlns:stream=\"%s\">%s</stream:features>"), NsStreams, *Features));
}

static void HandleAuth(IWebSocketClientConnection& Connection, FSession& Session, const FString& Xml)
{
	// PLAIN payload is "authzid\0authcid\0password"
	TArray<uint8> Payload;
	TArray<FString> Credentials;
	if (GetAttribute(GetRootTag(Xml), TEXT("mechanism")) == TEXT("PLAIN") && FBase64::Decode(GetRootText(Xml).TrimStartAndEnd(), Payload))
	{
		int32 PartStart = 0;
		for (int32 Index = 0; Index <= Payload.Num(); ++Index)
		{
			if (Index == Payload.Num() || Payload[Index] == 0)
			{
				const FUTF8ToTCHAR Part(reinterpret_cast<const UTF8CHAR*>(Payload.GetData() + PartStart), Index - PartStart);
				Credentials.Add(FString::ConstructFromPtrSize(Part.Get(), Part.Length()));
				PartStart = Index + 1;
			}
		}
	}

	if (Credentials.Num() != 3)
	{
		Connection.SendText(FString::Printf(TEXT("<failure xmlns=\"%s\"><not-authorized/></failure>"), NsSasl));
		return;
	}

	Session.User = Credentials[1];
	Session.bAuthenticated = true;
	Connection.SendText(FString::Printf(TEXT("<success xmlns=\"%s\"/>"), NsSasl));
}

static void ApplyScenarioAfterLogin(IWebSocketClientConnection& Connection, FSession& Session)
{
	if (Session.User == ScenarioStopRespondingAfterLogin)
	{
		Session.bStoppedResponding = true;
	}
	else if (Session.User == ScenarioCloseAfterLogin)
	{
		Connection.Close(1000);
	}
}

static void HandleIq(IWebSocketClientConnection& Connection, FSession& Session, const FString& Xml)
{
	const FString RootTag = GetRootTag(Xml);
	const FString IqId = GetAttribute(RootTag, TEXT("id"));
	const FString IqType = GetAttribute(RootTag, TEXT("type"));

	if (GetChildText(Xml, TEXT("bind")).IsSet() && IqType == TEXT("set"))
	{
		FString Resource = GetChildText(Xml, TEXT("resource")).Get(FString());
		if (Resource.IsEmpty())
		{
			Resource = FGuid::NewGuid().ToString(EGuidFormats::Digits);
		}
		Session.Jid = FString::Printf(TEXT("%s@%s/%s"), *Session.User, *Session.Domain, *Resource);
		Connection.SendText(FString::Printf(TEXT("<iq xmlns=\"%s\" type=\"result\" id=\"%s\"><bind xmlns=\"%s\"><jid>%s</jid></bind></iq>"),
			NsClient, *IqId, NsBind, *EscapeXml(Session.Jid)));
		ApplyScenarioAfterLogin(Connection, Session);
	}
	else if (IqType == TEXT("get") || IqType == TEXT("set"))
	{
		Connection.SendText(FString::Printf(TEXT("<iq xmlns=\"%s\" type=\"result\" id=\"%s\" from=\"%s\" to=\"%s\"/>"),
			NsClient, *IqId, *EscapeXml(Session.Domain), *EscapeXml(Session.Jid)));
	}
}

static void HandleMessage(IWebSocketClientConnection& Connection, FSession& Session, const FString& Xml)
{
	const TOptional<FString> Body = GetChildText(Xml, TEXT("body"));
	if (!Body.IsSet())
	{
		return;
	}

	FString Recipient = GetAttribute(GetRootTag(Xml), TEXT("to"));
	if (Recipient.IsEmpty())
	{
		Recipient = EscapeXml(Session.Jid);
	}

	// The body and recipient are still escaped as the client sent them
	Connection.SendText(FString::Printf(TEXT("<message xmlns=\"%s\" from=\"%s\" to=\"%s\" id=\"%s\"><body>%s</body></message>"),
		NsClient, *Recipient, *EscapeXml(Session.Jid), *FGuid::NewGuid().ToString(EGuidFormats::Digits), *Body.GetValue()));
}

} // namespace UE::WebTestsServer::Xmpp

bool IsXmppPath(const FString& Path)
{
	// FXmppServer builds the websocket url as "<ServerAddr>:<ServerPort>" without a path, so XMPP is served from the root
	return Path.IsEmpty() || Path == TEXT("/");
}

void HandleXmppConnected(const TSharedRef<IWebSocketClientConnection>& Connection)
{
	// The first message can be dispatched before the connected event, don't reset the session it started
	UE::WebTestsServer::Xmpp::Sessions.FindOrAdd(&Connection.Get());
}

void HandleXmppMessage(const TSharedRef<IWebSocketClientConnection>& Connection, const FString& Message)
{
	using namespace UE::WebTestsServer::Xmpp;

	FSession& Session = Sessions.FindOrAdd(&Connection.Get());
	if (Session.bStoppedResponding)
	{
		// Behave like a connection that died without a FIN: keep the socket open but never answer
		return;
	}

	const FString Name = GetRootName(Message);
	if (Name == TEXT("open"))
	{
		HandleOpen(*Connection, Session, Message);
	}
	else if (Name == TEXT("close"))
	{
		Connection->SendText(FString::Printf(TEXT("<close xmlns=\"%s\"/>"), NsFraming));
		Connection->Close(1000);
	}
	else if (Name == TEXT("auth"))
	{
		HandleAuth(*Connection, Session, Message);
	}
	else if (Name == TEXT("iq"))
	{
		HandleIq(*Connection, Session, Message);
	}
	else if (Name == TEXT("message"))
	{
		HandleMessage(*Connection, Session, Message);
	}
}

void HandleXmppDisconnected(const TSharedRef<IWebSocketClientConnection>& Connection)
{
	UE::WebTestsServer::Xmpp::Sessions.Remove(&Connection.Get());
}
