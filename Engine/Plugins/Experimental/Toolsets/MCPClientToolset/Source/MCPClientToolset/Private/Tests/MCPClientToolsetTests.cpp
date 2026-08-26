// Copyright Epic Games, Inc. All Rights Reserved.

#include "Dom/JsonObject.h"
#include "Dom/JsonValue.h"
#include "MCPClientToolset/MCPClientToolset.h"
#include "MCPClientToolset/MCPClientToolsetSubsystem.h"
#include "MCPClientToolset/MCPToolsetSettings.h"
#include "Misc/AutomationTest.h"
#include "Serialization/JsonReader.h"
#include "Serialization/JsonSerializer.h"

#if WITH_DEV_AUTOMATION_TESTS

BEGIN_DEFINE_SPEC(FMCPClientToolsetSpec,
	"Editor.Plugins.MCPClientToolset.MCPClientToolset",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::ProductFilter)

	// Parse `Json` and return its root object. Used by the schema/result tests to inspect
	// the helper's output structurally rather than via brittle string compare.
	static TSharedPtr<FJsonObject> ParseObject(const FString& Json)
	{
		TSharedPtr<FJsonObject> Out;
		TSharedRef<TJsonReader<>> Reader = TJsonReaderFactory<>::Create(Json);
		FJsonSerializer::Deserialize(Reader, Out);
		return Out;
	}

	// A schema is already parsed, so this hands back its object directly.
	static TSharedPtr<FJsonObject> ParseObject(const UE::ToolsetRegistry::FToolsetJsonSchema& Schema)
	{
		return Schema.GetJsonObject();
	}

	// Convenience: build an MCP-style tool descriptor `{name, inputSchema:{...extras}, execution:{}}`
	// for the schema-stripping tests.
	static TSharedPtr<FJsonValue> MakeToolWithSchemaExtras(const FString& Name)
	{
		TSharedPtr<FJsonObject> InputSchema = MakeShared<FJsonObject>();
		InputSchema->SetStringField(TEXT("type"),                 TEXT("object"));
		InputSchema->SetStringField(TEXT("title"),                TEXT("should-be-stripped"));
		InputSchema->SetStringField(TEXT("$schema"),              TEXT("should-be-stripped"));
		InputSchema->SetBoolField  (TEXT("additionalProperties"), false);

		TSharedPtr<FJsonObject> Tool = MakeShared<FJsonObject>();
		Tool->SetStringField (TEXT("name"),        Name);
		Tool->SetObjectField (TEXT("inputSchema"), InputSchema);
		Tool->SetObjectField (TEXT("execution"),   MakeShared<FJsonObject>());
		return MakeShared<FJsonValueObject>(Tool);
	}

	// "ba78..." for "abc" et al. Helpers for the SHA-256 spec.
	static FString HashHex(const FString& Input)
	{
		FTCHARToUTF8 Utf8(*Input);
		uint8 Hash[32];
		UE::ToolsetRegistry::FMCPClientToolset::ComputeSHA256(
			reinterpret_cast<const uint8*>(Utf8.Get()),
			static_cast<uint32>(Utf8.Length()),
			Hash);
		return BytesToHexLower(Hash, 32);
	}
END_DEFINE_SPEC(FMCPClientToolsetSpec)

void FMCPClientToolsetSpec::Define()
{
	using FMCP = UE::ToolsetRegistry::FMCPClientToolset;

	// -------------------------------------------------------------------------
	// Mid-session OAuth refresh decision predicate.
	// -------------------------------------------------------------------------
	Describe(TEXT("ShouldProactivelyRefresh"), [this]()
	{
		const FDateTime Now(2026, 6, 1, 12, 0, 0);
		const FTimespan Window = FTimespan::FromMinutes(5.0);

		It(TEXT("leaves a token valid for an hour alone"), [this, Now, Window]()
		{
			TestFalse(TEXT("1h out"),
				FMCP::ShouldProactivelyRefresh(Now + FTimespan::FromHours(1.0), Now, Window));
		});

		It(TEXT("refreshes a token expiring inside the window"), [this, Now, Window]()
		{
			TestTrue(TEXT("2m out"),
				FMCP::ShouldProactivelyRefresh(Now + FTimespan::FromMinutes(2.0), Now, Window));
		});

		It(TEXT("refreshes an already-expired token"), [this, Now, Window]()
		{
			TestTrue(TEXT("1m past"),
				FMCP::ShouldProactivelyRefresh(Now - FTimespan::FromMinutes(1.0), Now, Window));
		});

		It(TEXT("refreshes at the window boundary"), [this, Now, Window]()
		{
			TestTrue(TEXT("exactly at boundary"),
				FMCP::ShouldProactivelyRefresh(Now + Window, Now, Window));
		});

		It(TEXT("leaves a token just outside the window alone"), [this, Now, Window]()
		{
			TestFalse(TEXT("window + 1s"),
				FMCP::ShouldProactivelyRefresh(Now + Window + FTimespan::FromSeconds(1.0), Now, Window));
		});
	});

	// -------------------------------------------------------------------------
	// Streamable HTTP session-expiry signal. Requires both 404 and JSON-RPC -32000
	// "Session not found" so an unrelated 404 (path typo, etc.) doesn't trigger reinit.
	// -------------------------------------------------------------------------
	Describe(TEXT("IsSessionExpired"), [this]()
	{
		It(TEXT("matches 404 + -32000 together"), [this]()
		{
			TestTrue(TEXT("both signals"), FMCP::IsSessionExpired(404, -32000));
		});

		It(TEXT("rejects 404 with any other JSON-RPC error code"), [this]()
		{
			TestFalse(TEXT("404 + 0"),      FMCP::IsSessionExpired(404, 0));
			TestFalse(TEXT("404 + -32601"), FMCP::IsSessionExpired(404, -32601)); // method not found
		});

		It(TEXT("rejects -32000 paired with any non-404 HTTP code"), [this]()
		{
			TestFalse(TEXT("200 + -32000"), FMCP::IsSessionExpired(200, -32000));
			TestFalse(TEXT("500 + -32000"), FMCP::IsSessionExpired(500, -32000));
		});

		It(TEXT("rejects unrelated failures"), [this]()
		{
			TestFalse(TEXT("0 + 0"),        FMCP::IsSessionExpired(0, 0));
			TestFalse(TEXT("401 + 0"),      FMCP::IsSessionExpired(401, 0));
		});
	});

	// -------------------------------------------------------------------------
	// OAuth callback port selection. Non-zero = bind the one allowlisted port;
	// zero = auto-scan the ephemeral range.
	// -------------------------------------------------------------------------
	Describe(TEXT("UseFixedOAuthPort"), [this]()
	{
		It(TEXT("treats a non-zero port as fixed"), [this]()
		{
			TestTrue(TEXT("allowlisted port"), FMCP::UseFixedOAuthPort(53682));
		});

		It(TEXT("treats zero as auto-scan"), [this]()
		{
			TestFalse(TEXT("auto-scan"), FMCP::UseFixedOAuthPort(0));
		});
	});

	// -------------------------------------------------------------------------
	// Pull `error.code` out of a JSON-RPC body so the recovery hook can distinguish
	// session expiry (-32000) from a coincidental 404.
	// -------------------------------------------------------------------------
	Describe(TEXT("ExtractJsonRpcErrorCode"), [this]()
	{
		auto ToBody = [](const char* Text) -> TArray<uint8>
		{
			const int32 Len = static_cast<int32>(FCStringAnsi::Strlen(Text));
			return TArray<uint8>(reinterpret_cast<const uint8*>(Text), Len);
		};

		It(TEXT("returns the code from a JSON-RPC error response"), [this, ToBody]()
		{
			const TArray<uint8> Body = ToBody(
				"{\"jsonrpc\":\"2.0\",\"id\":1,\"error\":{\"code\":-32000,\"message\":\"Session not found.\"}}");
			TestEqual(TEXT("code"), FMCP::ExtractJsonRpcErrorCode(Body), -32000);
		});

		It(TEXT("returns 0 for a JSON-RPC success response (no error field)"), [this, ToBody]()
		{
			const TArray<uint8> Body = ToBody("{\"jsonrpc\":\"2.0\",\"id\":1,\"result\":{}}");
			TestEqual(TEXT("no error"), FMCP::ExtractJsonRpcErrorCode(Body), 0);
		});

		It(TEXT("returns 0 for an empty body"), [this]()
		{
			TestEqual(TEXT("empty"), FMCP::ExtractJsonRpcErrorCode(TArray<uint8>()), 0);
		});

		It(TEXT("returns 0 for malformed JSON"), [this, ToBody]()
		{
			const TArray<uint8> Body = ToBody("not json");
			TestEqual(TEXT("malformed"), FMCP::ExtractJsonRpcErrorCode(Body), 0);
		});

		It(TEXT("returns 0 when the error object has no code field"), [this, ToBody]()
		{
			const TArray<uint8> Body = ToBody(
				"{\"jsonrpc\":\"2.0\",\"id\":1,\"error\":{\"message\":\"Cryptic.\"}}");
			TestEqual(TEXT("no code field"), FMCP::ExtractJsonRpcErrorCode(Body), 0);
		});
	});

	// -------------------------------------------------------------------------
	// Failed-request log excerpt: gives upstream call failures a diagnostic
	// trail (status/reason) in the log.
	// -------------------------------------------------------------------------
	Describe(TEXT("TruncatedBodyForLog"), [this]()
	{
		auto ToBody = [](const char* Text) -> TArray<uint8>
		{
			const int32 Len = static_cast<int32>(FCStringAnsi::Strlen(Text));
			return TArray<uint8>(reinterpret_cast<const uint8*>(Text), Len);
		};

		It(TEXT("returns a placeholder for an empty body"), [this]()
		{
			TestEqual(TEXT("no body"), FMCP::TruncatedBodyForLog(TArray<uint8>()), TEXT("<no body>"));
		});

		It(TEXT("returns the full body when under the cap"), [this, ToBody]()
		{
			const TArray<uint8> Body = ToBody("unknown client_id");
			TestEqual(TEXT("full body"), FMCP::TruncatedBodyForLog(Body), TEXT("unknown client_id"));
		});

		It(TEXT("truncates a body over the cap and marks it truncated"), [this]()
		{
			TArray<uint8> Body;
			Body.Init('x', FMCP::MaxLogBodyBytes + 500);

			const FString Result = FMCP::TruncatedBodyForLog(Body);
			TestTrue(TEXT("marked truncated"), Result.EndsWith(TEXT("...(truncated)")));

			FString ExpectedPrefix;
			for (int32 Index = 0; Index < FMCP::MaxLogBodyBytes; ++Index)
			{
				ExpectedPrefix.AppendChar(TEXT('x'));
			}
			TestEqual(TEXT("kept exactly the cap's worth of the body"),
				Result.LeftChop(FString(TEXT("...(truncated)")).Len()), ExpectedPrefix);
		});

		It(TEXT("does not mark a body exactly at the cap as truncated"), [this]()
		{
			TArray<uint8> Body;
			Body.Init('x', FMCP::MaxLogBodyBytes);

			const FString Result = FMCP::TruncatedBodyForLog(Body);
			TestFalse(TEXT("not marked truncated"), Result.EndsWith(TEXT("...(truncated)")));
			TestEqual(TEXT("full body kept"), Result.Len(), FMCP::MaxLogBodyBytes);
		});

		It(TEXT("does not crash when the cut splits a multi-byte UTF-8 sequence"), [this]()
		{
			TArray<uint8> Body;
			Body.Init('a', FMCP::MaxLogBodyBytes - 1);
			// A 3-byte UTF-8 sequence (the euro sign) straddling the cap boundary: its first byte
			// lands at the last kept position, the other two are cut off.
			Body.Add(0xE2);
			Body.Add(0x82);
			Body.Add(0xAC);
			Body.Add('b'); // a few trailing bytes past the cap, also dropped

			const FString Result = FMCP::TruncatedBodyForLog(Body);
			TestTrue(TEXT("marked truncated"), Result.EndsWith(TEXT("...(truncated)")));
			// The exact mangled tail character is unspecified (a split sequence is accepted, not
			// corrected) - this only asserts the function returns cleanly instead of crashing.
		});
	});

	// -------------------------------------------------------------------------
	// SSE framing - events end at "\n\n" (LF) or "\r\n\r\n" (CRLF), whichever
	// appears first. The extractor mutates the buffer; partial events stay put.
	// -------------------------------------------------------------------------
	Describe(TEXT("ExtractSSEEventBlock"), [this]()
	{
		It(TEXT("pops successive LF-delimited events and drains the buffer"), [this]()
		{
			FString Buffer = TEXT("data: one\n\ndata: two\n\n");
			FString Block;
			TestTrue (TEXT("first extracted"),  FMCP::ExtractSSEEventBlock(Buffer, Block));
			TestEqual(TEXT("first block"),      Block, TEXT("data: one"));
			TestTrue (TEXT("second extracted"), FMCP::ExtractSSEEventBlock(Buffer, Block));
			TestEqual(TEXT("second block"),     Block, TEXT("data: two"));
			TestFalse(TEXT("buffer drained"),   FMCP::ExtractSSEEventBlock(Buffer, Block));
		});

		It(TEXT("accepts CRLF-delimited events"), [this]()
		{
			FString Buffer = TEXT("data: one\r\n\r\ndata: two\r\n\r\n");
			FString Block;
			TestTrue (TEXT("first extracted"),  FMCP::ExtractSSEEventBlock(Buffer, Block));
			TestEqual(TEXT("first block"),      Block, TEXT("data: one"));
			TestTrue (TEXT("second extracted"), FMCP::ExtractSSEEventBlock(Buffer, Block));
		});

		It(TEXT("leaves a partial event in the buffer until terminated"), [this]()
		{
			FString Buffer = TEXT("data: partial");
			FString Block;
			TestFalse(TEXT("no event yet"),     FMCP::ExtractSSEEventBlock(Buffer, Block));
			TestEqual(TEXT("buffer untouched"), Buffer, TEXT("data: partial"));
		});
	});

	// -------------------------------------------------------------------------
	// Per WHATWG SSE 9.2, multiple `data:` lines within a single event concatenate with LF.
	// -------------------------------------------------------------------------
	Describe(TEXT("ParseSSEEventBlock"), [this]()
	{
		It(TEXT("defaults the event type to \"message\""), [this]()
		{
			FString EventType, EventData;
			TestTrue (TEXT("parsed"),       FMCP::ParseSSEEventBlock(TEXT("data: hello"), EventType, EventData));
			TestEqual(TEXT("default type"), EventType, TEXT("message"));
			TestEqual(TEXT("data body"),    EventData, TEXT("hello"));
		});

		It(TEXT("concatenates multi-line data: fields with LF (regression)"), [this]()
		{
			FString EventType, EventData;
			const FString Block = TEXT("data: {\"part1\":\ndata: \"value\"}");
			TestTrue (TEXT("parsed"), FMCP::ParseSSEEventBlock(Block, EventType, EventData));
			TestEqual(TEXT("multi-line concatenated"),
				EventData, TEXT("{\"part1\":\n\"value\"}"));
		});

		It(TEXT("captures the event: field"), [this]()
		{
			FString EventType, EventData;
			const FString Block = TEXT("event: endpoint\ndata: /message?sessionId=abc");
			TestTrue (TEXT("parsed"),     FMCP::ParseSSEEventBlock(Block, EventType, EventData));
			TestEqual(TEXT("event type"), EventType, TEXT("endpoint"));
			TestEqual(TEXT("event data"), EventData, TEXT("/message?sessionId=abc"));
		});

		It(TEXT("ignores id:, retry:, and comment lines"), [this]()
		{
			FString EventType, EventData;
			const FString Block = TEXT(": comment\nid: 42\nretry: 1000\ndata: payload");
			TestTrue (TEXT("parsed"),                FMCP::ParseSSEEventBlock(Block, EventType, EventData));
			TestEqual(TEXT("only data: line kept"),  EventData, TEXT("payload"));
		});

		It(TEXT("returns false when the block has no data: line"), [this]()
		{
			FString EventType, EventData;
			TestFalse(TEXT("data-less block"),
				FMCP::ParseSSEEventBlock(TEXT("event: heartbeat"), EventType, EventData));
		});

		It(TEXT("trims a trailing \\r from a CRLF line ending"), [this]()
		{
			FString EventType, EventData;
			TestTrue (TEXT("parsed"),       FMCP::ParseSSEEventBlock(TEXT("data: hello\r"), EventType, EventData));
			TestEqual(TEXT("trimmed body"), EventData, TEXT("hello"));
		});
	});

	// -------------------------------------------------------------------------
	// Token at-rest encryption - round-trips with a per-user key, fails closed
	// on wrong key / corruption (length-prefix sanity check; ECB has no MAC).
	// -------------------------------------------------------------------------
	Describe(TEXT("EncryptTokenForStorage / DecryptTokenFromStorage"), [this]()
	{
		TArray<uint8> Key;
		Key.SetNumUninitialized(FMCP::OAuthTokenKeySize);
		for (int32 i = 0; i < Key.Num(); ++i) { Key[i] = static_cast<uint8>(i); }

		const FString Plaintext = TEXT("eyJhbGciOiJIUzI1NiJ9.payload-with-unicode-✨.sig");

		It(TEXT("round-trips a non-trivial UTF-8 token"), [this, Key, Plaintext]()
		{
			const FString Blob = FMCP::EncryptTokenForStorage(Plaintext, Key);
			TestFalse(TEXT("ciphertext non-empty"), Blob.IsEmpty());
			TestNotEqual(TEXT("ciphertext != plaintext"), Blob, Plaintext);
			TestEqual(TEXT("round-trip"), FMCP::DecryptTokenFromStorage(Blob, Key), Plaintext);
		});

		It(TEXT("encrypts different plaintexts to different blobs"), [this, Key, Plaintext]()
		{
			const FString A = FMCP::EncryptTokenForStorage(Plaintext,                Key);
			const FString B = FMCP::EncryptTokenForStorage(Plaintext + TEXT("X"),    Key);
			TestNotEqual(TEXT("distinct blobs"), A, B);
		});

		It(TEXT("fails to decrypt with the wrong key"), [this, Key, Plaintext]()
		{
			const FString Blob = FMCP::EncryptTokenForStorage(Plaintext, Key);
			TArray<uint8> WrongKey = Key;
			WrongKey[0] ^= 0xFF;
			TestTrue(TEXT("decrypt rejected"), FMCP::DecryptTokenFromStorage(Blob, WrongKey).IsEmpty());
		});

		It(TEXT("rejects a non-blob string (plaintext residue from a pre-encryption build)"), [this, Key]()
		{
			TestTrue(TEXT("rejected"),
				FMCP::DecryptTokenFromStorage(TEXT("not-encrypted-just-a-string"), Key).IsEmpty());
		});

		It(TEXT("returns empty for an empty plaintext"), [this, Key]()
		{
			TestTrue(TEXT("empty in, empty out"),
				FMCP::EncryptTokenForStorage(FString(), Key).IsEmpty());
		});

		It(TEXT("returns empty when the key is the wrong size"), [this, Plaintext]()
		{
			TArray<uint8> ShortKey;
			ShortKey.SetNumZeroed(FMCP::OAuthTokenKeySize - 1);
			TestTrue(TEXT("short key on encrypt"),
				FMCP::EncryptTokenForStorage(Plaintext, ShortKey).IsEmpty());
			TestTrue(TEXT("short key on decrypt"),
				FMCP::DecryptTokenFromStorage(TEXT("anything"), ShortKey).IsEmpty());
		});
	});

	// -------------------------------------------------------------------------
	// Auth header precedence - OAuth bearer wins over a configured static API key,
	// so a refresh silently takes effect on the next request.
	// -------------------------------------------------------------------------
	Describe(TEXT("BuildAuthHeader"), [this]()
	{
		It(TEXT("uses the OAuth access token when present"), [this]()
		{
			TestEqual(TEXT("bearer of access token"),
				FMCP::BuildAuthHeader(TEXT("access"), TEXT("api")), TEXT("Bearer access"));
		});

		It(TEXT("falls back to the API key when no access token is set"), [this]()
		{
			TestEqual(TEXT("bearer of api key"),
				FMCP::BuildAuthHeader(FString(), TEXT("api")), TEXT("Bearer api"));
		});

		It(TEXT("returns empty when neither is set"), [this]()
		{
			TestEqual(TEXT("empty"), FMCP::BuildAuthHeader(FString(), FString()), FString());
		});
	});

	// -------------------------------------------------------------------------
	// LLM-visible toolset description: user-supplied value wins, otherwise a generic
	// fallback that at least names the server (better than a bare token).
	// -------------------------------------------------------------------------
	Describe(TEXT("BuildToolsetDescription"), [this]()
	{
		It(TEXT("returns the user-supplied description verbatim"), [this]()
		{
			TestEqual(TEXT("description passed through"),
				FMCP::BuildToolsetDescription(TEXT("Reads and writes Jira issues."), TEXT("Jira")),
				TEXT("Reads and writes Jira issues."));
		});

		It(TEXT("falls back to a generic line naming the server when empty"), [this]()
		{
			const FString Out = FMCP::BuildToolsetDescription(FString(), TEXT("Jira"));
			TestFalse(TEXT("non-empty fallback"), Out.IsEmpty());
			TestTrue (TEXT("names the server"),  Out.Contains(TEXT("Jira")));
		});

		It(TEXT("returns the base unchanged when instructions are empty"), [this]()
		{
			TestEqual(TEXT("unchanged"),
				FMCP::BuildToolsetDescription(TEXT("Base."), TEXT("Svc"), FString()), TEXT("Base."));
		});

		It(TEXT("appends the instructions preamble blank-line-separated when present"), [this]()
		{
			TestEqual(TEXT("composed"),
				FMCP::BuildToolsetDescription(TEXT("Base."), TEXT("Svc"), TEXT("Rules.")),
				TEXT("Base.\n\nRules."));
		});
	});

	// -------------------------------------------------------------------------
	// INI section sanitization - non-alphanumeric chars become '_' so two server
	// names can't collide through a punctuation difference and share a section.
	// -------------------------------------------------------------------------
	Describe(TEXT("GetOAuthConfigSection"), [this]()
	{
		It(TEXT("prefixes a plain alphanumeric name"), [this]()
		{
			TestEqual(TEXT("plain"),
				FMCP::GetOAuthConfigSection(TEXT("MyServer123")),
				TEXT("MCPClientToolset_OAuth_MyServer123"));
		});

		It(TEXT("replaces every non-alphanumeric character with underscore"), [this]()
		{
			TestEqual(TEXT("punctuation collapsed"),
				FMCP::GetOAuthConfigSection(TEXT("My Server/With.Stuff!")),
				TEXT("MCPClientToolset_OAuth_My_Server_With_Stuff_"));
		});

		It(TEXT("handles an empty server name"), [this]()
		{
			TestEqual(TEXT("empty"),
				FMCP::GetOAuthConfigSection(FString()),
				TEXT("MCPClientToolset_OAuth_"));
		});
	});

	// -------------------------------------------------------------------------
	// Authorize-URL construction - shared by the browser launch and the pre-redirect
	// client-validation probe, so both send an identically-shaped request.
	// -------------------------------------------------------------------------
	Describe(TEXT("BuildAuthorizeUrl"), [this]()
	{
		It(TEXT("assembles the PKCE authorization-code query with a fixed S256 method"), [this]()
		{
			const FString Url = FMCP::BuildAuthorizeUrl(
				TEXT("https://gw.example/oauth/authorize"), TEXT("client-abc"),
				TEXT("http://localhost:49152/callback"), TEXT("mcp:tools"),
				TEXT("statehex"), TEXT("challenge123"));

			TestTrue(TEXT("endpoint prefix"), Url.StartsWith(TEXT("https://gw.example/oauth/authorize?")));
			TestTrue(TEXT("response_type"),   Url.Contains(TEXT("response_type=code")));
			TestTrue(TEXT("client_id"),       Url.Contains(TEXT("client_id=client-abc")));
			TestTrue(TEXT("state"),           Url.Contains(TEXT("state=statehex")));
			TestTrue(TEXT("code_challenge"),  Url.Contains(TEXT("code_challenge=challenge123")));
			TestTrue(TEXT("S256 method"),     Url.Contains(TEXT("code_challenge_method=S256")));
		});

		It(TEXT("URL-encodes the redirect URI and a multi-token scope"), [this]()
		{
			const FString Url = FMCP::BuildAuthorizeUrl(
				TEXT("https://gw.example/oauth/authorize"), TEXT("id"),
				TEXT("http://localhost:49152/callback"), TEXT("read:me offline_access"),
				TEXT("s"), TEXT("c"));

			// ':' and '/' in the redirect URI and the space in the scope must be percent-encoded.
			TestTrue(TEXT("redirect encoded"),
				Url.Contains(TEXT("redirect_uri=http%3A%2F%2Flocalhost%3A49152%2Fcallback")));
			TestTrue(TEXT("scope space encoded"), Url.Contains(TEXT("scope=read%3Ame%20offline_access")));
			TestFalse(TEXT("no raw space"),        Url.Contains(TEXT(" ")));
		});
	});

	// -------------------------------------------------------------------------
	// Pre-redirect client probe verdict. A gateway that has forgotten a dynamically-
	// registered client answers the authorize endpoint with an OAuth error object; a
	// live client is redirected to the IdP login page (no "error" field). Fail-safe:
	// only a recognized error body is "dead"; everything else is treated as alive.
	// -------------------------------------------------------------------------
	Describe(TEXT("IsClientRejectedByProbe"), [this]()
	{
		It(TEXT("treats an OAuth error body as a rejected client"), [this]()
		{
			TestTrue(TEXT("unknown client_id"), FMCP::IsClientRejectedByProbe(
				TEXT("{\"error\":\"invalid_request\",\"error_description\":\"unknown client_id\"}")));
		});

		It(TEXT("treats a login page (no error field) as alive"), [this]()
		{
			TestFalse(TEXT("html login page"),
				FMCP::IsClientRejectedByProbe(TEXT("<html><body>Sign in</body></html>")));
		});

		It(TEXT("treats a JSON body without an error field as alive"), [this]()
		{
			TestFalse(TEXT("no error field"),
				FMCP::IsClientRejectedByProbe(TEXT("{\"status\":\"ok\"}")));
		});

		It(TEXT("treats an empty error field as alive"), [this]()
		{
			TestFalse(TEXT("empty error"),
				FMCP::IsClientRejectedByProbe(TEXT("{\"error\":\"\"}")));
		});

		It(TEXT("fails safe to alive on an empty or unparseable body"), [this]()
		{
			TestFalse(TEXT("empty body"), FMCP::IsClientRejectedByProbe(FString()));
			TestFalse(TEXT("not json"),   FMCP::IsClientRejectedByProbe(TEXT("not json")));
		});
	});

	// -------------------------------------------------------------------------
	// SSE-endpoint URL resolution - splices Data into ServerUrl, preserving
	// scheme + host + port and stripping any existing path component.
	// -------------------------------------------------------------------------
	Describe(TEXT("ResolveSSEEndpointUrl"), [this]()
	{
		It(TEXT("appends an absolute path under a bare server URL"), [this]()
		{
			TestEqual(TEXT("host + path"),
				FMCP::ResolveSSEEndpointUrl(TEXT("http://localhost:3000"), TEXT("/message?sid=abc")),
				TEXT("http://localhost:3000/message?sid=abc"));
		});

		It(TEXT("strips the existing path component before splicing"), [this]()
		{
			TestEqual(TEXT("path replaced"),
				FMCP::ResolveSSEEndpointUrl(TEXT("http://localhost:3000/sse"), TEXT("/message?sid=abc")),
				TEXT("http://localhost:3000/message?sid=abc"));
		});

		It(TEXT("normalizes a trailing slash on the server URL"), [this]()
		{
			TestEqual(TEXT("trailing slash dropped"),
				FMCP::ResolveSSEEndpointUrl(TEXT("http://localhost:3000/"), TEXT("/message")),
				TEXT("http://localhost:3000/message"));
		});

		It(TEXT("returns Data verbatim when it isn't an absolute path"), [this]()
		{
			TestEqual(TEXT("absolute URL passes through"),
				FMCP::ResolveSSEEndpointUrl(TEXT("http://localhost:3000"), TEXT("https://other.example/cb")),
				TEXT("https://other.example/cb"));
		});

		It(TEXT("falls back to concatenation when the base URL has no scheme delimiter"), [this]()
		{
			// Defensive - shouldn't happen in practice, but the helper must not crash on
			// a malformed configured ServerUrl.
			TestEqual(TEXT("concatenated"),
				FMCP::ResolveSSEEndpointUrl(TEXT("localhost:3000"), TEXT("/message")),
				TEXT("localhost:3000/message"));
		});
	});

	// -------------------------------------------------------------------------
	// MCP tool-result envelope - the backend's Pydantic model requires a JSON
	// object with a "text" field; bare scalars or strings get rejected.
	// -------------------------------------------------------------------------
	Describe(TEXT("MCPResultToString"), [this]()
	{
		It(TEXT("returns \"{}\" for a null result"), [this]()
		{
			TestEqual(TEXT("null -> empty object"),
				FMCP::MCPResultToString(nullptr), TEXT("{}"));
		});

		It(TEXT("falls back to serializing the whole object when content is missing"), [this]()
		{
			TSharedPtr<FJsonObject> Result = MakeShared<FJsonObject>();
			Result->SetBoolField  (TEXT("isError"), true);
			Result->SetStringField(TEXT("message"), TEXT("boom"));
			const TSharedPtr<FJsonObject> Parsed = ParseObject(FMCP::MCPResultToString(Result));
			if (TestTrue(TEXT("parsed"), Parsed.IsValid()))
			{
				bool bIsError = false;
				FString Message;
				TestTrue (TEXT("isError preserved"),
					Parsed->TryGetBoolField(TEXT("isError"), bIsError) && bIsError);
				TestTrue (TEXT("message preserved"),
					Parsed->TryGetStringField(TEXT("message"), Message));
				TestEqual(TEXT("message body"), Message, TEXT("boom"));
			}
		});

		It(TEXT("wraps a single text content item in {text: ...}"), [this]()
		{
			TSharedPtr<FJsonObject> Item = MakeShared<FJsonObject>();
			Item->SetStringField(TEXT("type"), TEXT("text"));
			Item->SetStringField(TEXT("text"), TEXT("hello"));

			TArray<TSharedPtr<FJsonValue>> Content;
			Content.Add(MakeShared<FJsonValueObject>(Item));

			TSharedPtr<FJsonObject> Result = MakeShared<FJsonObject>();
			Result->SetArrayField(TEXT("content"), Content);

			const TSharedPtr<FJsonObject> Parsed = ParseObject(FMCP::MCPResultToString(Result));
			if (TestTrue(TEXT("parsed"), Parsed.IsValid()))
			{
				FString Text;
				TestTrue (TEXT("text field present"), Parsed->TryGetStringField(TEXT("text"), Text));
				TestEqual(TEXT("text body"), Text, TEXT("hello"));
			}
		});

		It(TEXT("joins text with LF and forwards a well-formed image into content"), [this]()
		{
			auto MakeText = [](const TCHAR* Body)
			{
				TSharedPtr<FJsonObject> Item = MakeShared<FJsonObject>();
				Item->SetStringField(TEXT("type"), TEXT("text"));
				Item->SetStringField(TEXT("text"), Body);
				return MakeShared<FJsonValueObject>(Item);
			};
			TSharedPtr<FJsonObject> ImageItem = MakeShared<FJsonObject>();
			ImageItem->SetStringField(TEXT("type"),     TEXT("image"));
			ImageItem->SetStringField(TEXT("mimeType"), TEXT("image/webp"));
			ImageItem->SetStringField(TEXT("data"),     TEXT("QUJD")); // base64 "ABC"

			TArray<TSharedPtr<FJsonValue>> Content;
			Content.Add(MakeText(TEXT("alpha")));
			Content.Add(MakeShared<FJsonValueObject>(ImageItem));
			Content.Add(MakeText(TEXT("beta")));

			TSharedPtr<FJsonObject> Result = MakeShared<FJsonObject>();
			Result->SetArrayField(TEXT("content"), Content);

			const TSharedPtr<FJsonObject> Parsed = ParseObject(FMCP::MCPResultToString(Result));
			if (!TestTrue(TEXT("parsed"), Parsed.IsValid())) { return; }

			FString Text;
			TestTrue (TEXT("text field present"), Parsed->TryGetStringField(TEXT("text"), Text));
			TestEqual(TEXT("text joined with LF"), Text, TEXT("alpha\nbeta"));

			const TArray<TSharedPtr<FJsonValue>>* Images = nullptr;
			if (TestTrue(TEXT("content array present"), Parsed->TryGetArrayField(TEXT("content"), Images))
				&& TestEqual(TEXT("one image"), Images->Num(), 1))
			{
				const TSharedPtr<FJsonObject> Img = (*Images)[0]->AsObject();
				FString T, M, D;
				TestTrue (TEXT("type present"),     Img->TryGetStringField(TEXT("type"), T));
				TestEqual(TEXT("type == image"),    T, TEXT("image"));
				TestTrue (TEXT("mimeType present"), Img->TryGetStringField(TEXT("mimeType"), M));
				TestEqual(TEXT("mimeType"),         M, TEXT("image/webp"));
				TestTrue (TEXT("data present"),     Img->TryGetStringField(TEXT("data"), D));
				TestEqual(TEXT("data (base64)"),    D, TEXT("QUJD"));
			}
		});

		It(TEXT("preserves an image-only result into content (empty text)"), [this]()
		{
			TSharedPtr<FJsonObject> ImageItem = MakeShared<FJsonObject>();
			ImageItem->SetStringField(TEXT("type"),     TEXT("image"));
			ImageItem->SetStringField(TEXT("mimeType"), TEXT("image/png"));
			ImageItem->SetStringField(TEXT("data"),     TEXT("QUJD"));

			TArray<TSharedPtr<FJsonValue>> Content;
			Content.Add(MakeShared<FJsonValueObject>(ImageItem));

			TSharedPtr<FJsonObject> Result = MakeShared<FJsonObject>();
			Result->SetArrayField(TEXT("content"), Content);

			const TSharedPtr<FJsonObject> Parsed = ParseObject(FMCP::MCPResultToString(Result));
			if (!TestTrue(TEXT("parsed"), Parsed.IsValid())) { return; }

			FString Text;
			TestTrue (TEXT("text field present"), Parsed->TryGetStringField(TEXT("text"), Text));
			TestEqual(TEXT("text is empty"),      Text, FString());

			const TArray<TSharedPtr<FJsonValue>>* Images = nullptr;
			if (TestTrue(TEXT("content array present"), Parsed->TryGetArrayField(TEXT("content"), Images)))
			{
				TestEqual(TEXT("one image"), Images->Num(), 1);
			}
		});

		It(TEXT("skips a malformed image missing data or mimeType (defensive)"), [this]()
		{
			TSharedPtr<FJsonObject> NoMime = MakeShared<FJsonObject>();
			NoMime->SetStringField(TEXT("type"), TEXT("image"));
			NoMime->SetStringField(TEXT("data"), TEXT("QUJD")); // missing mimeType

			TSharedPtr<FJsonObject> NoData = MakeShared<FJsonObject>();
			NoData->SetStringField(TEXT("type"),     TEXT("image"));
			NoData->SetStringField(TEXT("mimeType"), TEXT("image/png")); // missing data

			TArray<TSharedPtr<FJsonValue>> Content;
			Content.Add(MakeShared<FJsonValueObject>(NoMime));
			Content.Add(MakeShared<FJsonValueObject>(NoData));

			TSharedPtr<FJsonObject> Result = MakeShared<FJsonObject>();
			Result->SetArrayField(TEXT("content"), Content);

			const TSharedPtr<FJsonObject> Parsed = ParseObject(FMCP::MCPResultToString(Result));
			if (!TestTrue(TEXT("parsed"), Parsed.IsValid())) { return; }

			// Both images are malformed and skipped, so no content array is emitted.
			const TArray<TSharedPtr<FJsonValue>>* Images = nullptr;
			TestFalse(TEXT("no content array for malformed images"),
				Parsed->TryGetArrayField(TEXT("content"), Images));
		});
	});

	// Schema-envelope construction. Tool-name qualification is dispatch-critical;
	// the field-stripping is silent-failure territory if a field slips through.
	// -------------------------------------------------------------------------
	Describe(TEXT("BuildSchemaFromMCPTools"), [this]()
	{
		It(TEXT("qualifies each tool name as ToolsetName.UnqualifiedName"), [this]()
		{
			TArray<TSharedPtr<FJsonValue>> Tools;
			Tools.Add(MakeToolWithSchemaExtras(TEXT("do_thing")));

			const TSharedPtr<FJsonObject> Parsed = ParseObject(
				FMCP::BuildSchemaFromMCPTools(TEXT("MyMCP"), TEXT("desc"), FString(), Tools));
			if (!TestTrue(TEXT("parsed"), Parsed.IsValid())) { return; }

			const TArray<TSharedPtr<FJsonValue>>* OutTools = nullptr;
			if (TestTrue(TEXT("tools array"), Parsed->TryGetArrayField(TEXT("tools"), OutTools)))
			{
				// The one real tool, plus the always-appended synthetic reconnect tool.
				if (TestEqual(TEXT("real tool plus reconnect tool"), OutTools->Num(), 2))
				{
					FString OutName;
					TestTrue(TEXT("name string"),
						(*OutTools)[0]->AsObject()->TryGetStringField(TEXT("name"), OutName));
					TestEqual(TEXT("name qualified"), OutName, TEXT("MyMCP.do_thing"));
				}
			}
		});

		It(TEXT("always appends a synthetic <Name>.reconnect tool"), [this]()
		{
			TArray<TSharedPtr<FJsonValue>> Tools;
			Tools.Add(MakeToolWithSchemaExtras(TEXT("do_thing")));

			const TSharedPtr<FJsonObject> Parsed = ParseObject(
				FMCP::BuildSchemaFromMCPTools(TEXT("MyMCP"), TEXT("desc"), FString(), Tools));
			if (!TestTrue(TEXT("parsed"), Parsed.IsValid())) { return; }

			const TArray<TSharedPtr<FJsonValue>>* OutTools = nullptr;
			if (!TestTrue(TEXT("tools array"), Parsed->TryGetArrayField(TEXT("tools"), OutTools))) { return; }
			if (!TestEqual(TEXT("real tool plus reconnect tool"), OutTools->Num(), 2)) { return; }

			FString OutName;
			TestTrue(TEXT("name string"),
				(*OutTools)[1]->AsObject()->TryGetStringField(TEXT("name"), OutName));
			TestEqual(TEXT("reconnect tool qualified"), OutName, TEXT("MyMCP.reconnect"));
		});

		It(TEXT("appends the reconnect tool even with zero real tools"), [this]()
		{
			TArray<TSharedPtr<FJsonValue>> Tools;

			const TSharedPtr<FJsonObject> Parsed = ParseObject(
				FMCP::BuildSchemaFromMCPTools(TEXT("MyMCP"), TEXT("desc"), FString(), Tools));
			if (!TestTrue(TEXT("parsed"), Parsed.IsValid())) { return; }

			const TArray<TSharedPtr<FJsonValue>>* OutTools = nullptr;
			if (TestTrue(TEXT("tools array"), Parsed->TryGetArrayField(TEXT("tools"), OutTools)))
			{
				TestEqual(TEXT("just the reconnect tool"), OutTools->Num(), 1);
			}
		});

		It(TEXT("emits the generic fallback description when description is empty"), [this]()
		{
			TArray<TSharedPtr<FJsonValue>> Tools;
			const TSharedPtr<FJsonObject> Parsed = ParseObject(
				FMCP::BuildSchemaFromMCPTools(TEXT("MyMCP"), FString(), FString(), Tools));
			if (!TestTrue(TEXT("parsed"), Parsed.IsValid())) { return; }

			FString Desc;
			TestTrue (TEXT("description string"), Parsed->TryGetStringField(TEXT("description"), Desc));
			TestEqual(TEXT("fallback names the server"),
				Desc, FMCP::BuildToolsetDescription(FString(), TEXT("MyMCP")));
		});

		It(TEXT("appends the server instructions preamble to the schema description"), [this]()
		{
			TArray<TSharedPtr<FJsonValue>> Tools;
			const TSharedPtr<FJsonObject> Parsed = ParseObject(
				FMCP::BuildSchemaFromMCPTools(TEXT("MyMCP"), TEXT("Base desc."), TEXT("Rule 1. Rule 2."), Tools));
			if (!TestTrue(TEXT("parsed"), Parsed.IsValid())) { return; }

			FString Desc;
			TestTrue(TEXT("description string"),        Parsed->TryGetStringField(TEXT("description"), Desc));
			TestTrue(TEXT("base description retained"), Desc.Contains(TEXT("Base desc.")));
			TestTrue(TEXT("instructions appended"),     Desc.Contains(TEXT("Rule 1. Rule 2.")));
		});

		It(TEXT("strips fields the backend rejects: execution, title, $schema, additionalProperties"), [this]()
		{
			TArray<TSharedPtr<FJsonValue>> Tools;
			Tools.Add(MakeToolWithSchemaExtras(TEXT("do_thing")));

			const TSharedPtr<FJsonObject> Parsed = ParseObject(
				FMCP::BuildSchemaFromMCPTools(TEXT("MyMCP"), TEXT("desc"), FString(), Tools));
			if (!TestTrue(TEXT("parsed"), Parsed.IsValid())) { return; }

			const TArray<TSharedPtr<FJsonValue>>* OutTools = nullptr;
			if (!TestTrue(TEXT("tools array"), Parsed->TryGetArrayField(TEXT("tools"), OutTools))) { return; }
			if (!TestEqual(TEXT("real tool plus reconnect tool"), OutTools->Num(), 2)) { return; }

			const TSharedPtr<FJsonObject> ToolObj = (*OutTools)[0]->AsObject();
			TestFalse(TEXT("execution stripped"), ToolObj->HasField(TEXT("execution")));

			const TSharedPtr<FJsonObject>* InputSchema = nullptr;
			if (TestTrue(TEXT("inputSchema present"), ToolObj->TryGetObjectField(TEXT("inputSchema"), InputSchema)))
			{
				TestFalse(TEXT("title stripped"),                (*InputSchema)->HasField(TEXT("title")));
				TestFalse(TEXT("$schema stripped"),              (*InputSchema)->HasField(TEXT("$schema")));
				TestFalse(TEXT("additionalProperties stripped"), (*InputSchema)->HasField(TEXT("additionalProperties")));
				TestTrue (TEXT("type preserved"),                (*InputSchema)->HasField(TEXT("type")));
			}
		});

		It(TEXT("skips non-object entries instead of crashing"), [this]()
		{
			TArray<TSharedPtr<FJsonValue>> Tools;
			Tools.Add(MakeShared<FJsonValueString>(TEXT("not-a-tool"))); // malformed
			Tools.Add(MakeToolWithSchemaExtras(TEXT("real")));

			const TSharedPtr<FJsonObject> Parsed = ParseObject(
				FMCP::BuildSchemaFromMCPTools(TEXT("MyMCP"), TEXT("desc"), FString(), Tools));
			if (!TestTrue(TEXT("parsed"), Parsed.IsValid())) { return; }

			const TArray<TSharedPtr<FJsonValue>>* OutTools = nullptr;
			if (TestTrue(TEXT("tools array"), Parsed->TryGetArrayField(TEXT("tools"), OutTools)))
			{
				// The malformed entry is dropped; "real" plus the appended reconnect tool remain.
				TestEqual(TEXT("malformed entry skipped"), OutTools->Num(), 2);
			}
		});

		It(TEXT("skips the synthetic reconnect tool when a real tool collides with it"), [this]()
		{
			// Case-insensitive on purpose: FString comparison (and TSet<FString> hashing) is
			// case-insensitive, so "Reconnect" collides with the synthetic tool exactly as much as
			// an exact-case "reconnect" would.
			TArray<TSharedPtr<FJsonValue>> Tools;
			Tools.Add(MakeToolWithSchemaExtras(TEXT("Reconnect")));

			bool bHasCollision = false;
			const TSharedPtr<FJsonObject> Parsed = ParseObject(
				FMCP::BuildSchemaFromMCPTools(TEXT("MyMCP"), TEXT("desc"), FString(), Tools, &bHasCollision));
			if (!TestTrue(TEXT("parsed"), Parsed.IsValid())) { return; }
			TestTrue(TEXT("collision reported to caller"), bHasCollision);

			const TArray<TSharedPtr<FJsonValue>>* OutTools = nullptr;
			if (TestTrue(TEXT("tools array"), Parsed->TryGetArrayField(TEXT("tools"), OutTools)))
			{
				// Only the real tool - no second, shadowing "reconnect" entry.
				if (TestEqual(TEXT("just the real tool"), OutTools->Num(), 1))
				{
					FString OutName;
					TestTrue(TEXT("name string"),
						(*OutTools)[0]->AsObject()->TryGetStringField(TEXT("name"), OutName));
					TestEqual(TEXT("real tool kept, unshadowed"), OutName, TEXT("MyMCP.Reconnect"));
				}
			}
		});

		It(TEXT("reports no collision when no real tool is named 'reconnect'"), [this]()
		{
			TArray<TSharedPtr<FJsonValue>> Tools;
			Tools.Add(MakeToolWithSchemaExtras(TEXT("do_thing")));

			bool bHasCollision = true; // starts true so the assertion below proves it was cleared
			FMCP::BuildSchemaFromMCPTools(TEXT("MyMCP"), TEXT("desc"), FString(), Tools, &bHasCollision);
			TestFalse(TEXT("no collision reported"), bHasCollision);
		});
	});

	// -------------------------------------------------------------------------
	// The reconnect intercept in ExecuteToolInternal, exercised directly via FPrivateToken - no
	// live connection or network round trip involved, just the tool-dispatch short-circuit itself.
	// -------------------------------------------------------------------------
	Describe(TEXT("ExecuteToolInternal reconnect intercept"), [this]()
	{
		It(TEXT("short-circuits with the reconnecting status, deferring the actual reconnect"), [this]()
		{
			FMCP::FConfig Config;
			Config.Name = TEXT("MyMCP");
			// Heap-backed, not a stack reference: the actual call is deferred to a ticker that
			// fires on some later tick, possibly after this It block has already returned.
			TSharedRef<bool> bReconnectCalled = MakeShared<bool>(false);
			Config.OnReconnectRequested = [bReconnectCalled]() { *bReconnectCalled = true; };

			TSharedRef<FMCP> Toolset = MakeShared<FMCP>(FMCP::FPrivateToken{}, Config);
			TValueOrError<FString, FString> Result =
				Toolset->ExecuteToolInternal(
					TEXT("reconnect"), FString(),
					UE::ToolsetRegistry::FToolCancellationToken()).Get();

			if (!TestTrue(TEXT("resolved with a value"), Result.HasValue())) { return; }
			const TSharedPtr<FJsonObject> Parsed = ParseObject(Result.GetValue());
			if (!TestTrue(TEXT("parsed"), Parsed.IsValid())) { return; }
			FString Status;
			TestTrue(TEXT("has status field"), Parsed->TryGetStringField(TEXT("status"), Status));
			TestEqual(TEXT("status is reconnecting"), Status, TEXT("reconnecting"));

			// Deferred to the next tick (so ForceReconnect can safely drop the last reference to
			// this toolset without destroying `this` mid-call) - it hasn't run synchronously.
			TestFalse(TEXT("not called synchronously"), *bReconnectCalled);
		});

		It(TEXT("errors immediately when no owner is registered for this connection"), [this]()
		{
			FMCP::FConfig Config;
			Config.Name = TEXT("MyMCP");
			// OnReconnectRequested left unset.

			TSharedRef<FMCP> Toolset = MakeShared<FMCP>(FMCP::FPrivateToken{}, Config);
			TValueOrError<FString, FString> Result =
				Toolset->ExecuteToolInternal(
					TEXT("reconnect"), FString(),
					UE::ToolsetRegistry::FToolCancellationToken()).Get();

			TestTrue(TEXT("has error"), Result.HasError());
		});

		It(TEXT("falls through to the real server instead of shadowing a genuine 'reconnect' tool"), [this]()
		{
			FMCP::FConfig Config;
			Config.Name = TEXT("MyMCP");
			TSharedRef<bool> bReconnectCalled = MakeShared<bool>(false);
			Config.OnReconnectRequested = [bReconnectCalled]() { *bReconnectCalled = true; };

			TSharedRef<FMCP> Toolset = MakeShared<FMCP>(FMCP::FPrivateToken{}, Config);
			// As ApplyToolsListResult would set it, had the last tools/list included a real tool
			// literally named "reconnect" (see BuildSchemaFromMCPTools's collision detection).
			Toolset->bServerOwnsReconnectName = true;

			// No MessageEndpointUrl is configured on this bare toolset, so the fallthrough tools/call
			// path fails synchronously with "no response received" instead of hanging on real network
			// I/O - that failure mode itself is proof the local interceptor was bypassed: a shadowed
			// call would instead resolve immediately with the "reconnecting" status below.
			TValueOrError<FString, FString> Result =
				Toolset->ExecuteToolInternal(
					TEXT("reconnect"), FString(),
					UE::ToolsetRegistry::FToolCancellationToken()).Get();

			TestTrue(TEXT("reached the real tools/call path and failed there, not locally"),
				Result.HasError());
			TestFalse(TEXT("local reconnect handler never invoked"), *bReconnectCalled);
		});
	});

	// -------------------------------------------------------------------------
	// SHA-256 - hand-rolled implementation is checked against FIPS 180-2 / RFC
	// 6234 known vectors. Used by OAuth PKCE code-challenge generation, so a
	// wrong bit pattern would break every OAuth flow.
	// -------------------------------------------------------------------------
	Describe(TEXT("ComputeSHA256"), [this]()
	{
		It(TEXT("matches the empty-string vector"), [this]()
		{
			TestEqual(TEXT("SHA-256(\"\")"),
				HashHex(FString()),
				TEXT("e3b0c44298fc1c149afbf4c8996fb92427ae41e4649b934ca495991b7852b855"));
		});

		It(TEXT("matches the FIPS 180-2 single-block vector for \"abc\""), [this]()
		{
			TestEqual(TEXT("SHA-256(\"abc\")"),
				HashHex(TEXT("abc")),
				TEXT("ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad"));
		});

		It(TEXT("matches the FIPS 180-2 two-block vector"), [this]()
		{
			TestEqual(TEXT("SHA-256(two-block 56-char input)"),
				HashHex(TEXT("abcdbcdecdefdefgefghfghighijhijkijkljklmklmnlmnomnopnopq")),
				TEXT("248d6a61d20638b8e5c026930c3e6039a33ce45964ff2167f6ecedd419db06c1"));
		});

		It(TEXT("handles a 55-byte input (one less than the padding boundary)"), [this]()
		{
			FString Input;
			for (int32 i = 0; i < 55; ++i) { Input += TEXT("a"); }
			TestEqual(TEXT("digest length"), HashHex(Input).Len(), 64);
			TestEqual(TEXT("known vector"),
				HashHex(Input),
				TEXT("9f4390f8d30c2dd92ec9f095b65e2b9ae9b0a925a5258e241c9f1e910f734318"));
		});

		It(TEXT("handles a 64-byte input (exactly one block, padding rolls to the next)"), [this]()
		{
			FString Input;
			for (int32 i = 0; i < 64; ++i) { Input += TEXT("a"); }
			TestEqual(TEXT("digest length"), HashHex(Input).Len(), 64);
			TestEqual(TEXT("known vector"),
				HashHex(Input),
				TEXT("ffe054fe7ae0cb6dc65c3af9b61d5209f439851db43d0ba5997337df154668eb"));
		});
	});
}

// ---------------------------------------------------------------------------
// Subsystem refresh diff. ComputeRefreshActions is the pure core of the live
// settings-refresh: given desired settings and the subsystem-tracked configs,
// it returns the minimal unregister/register set, with no editor or registry.
// ---------------------------------------------------------------------------
BEGIN_DEFINE_SPEC(FMCPClientToolsetSubsystemSpec,
	"Editor.Plugins.MCPClientToolset.Subsystem",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::ProductFilter)

	// A minimal enabled HTTP server config; each test overrides only the fields it exercises.
	static FMCPServerConfig MakeConfig(const FString& Name, const FString& Url)
	{
		FMCPServerConfig Cfg;
		Cfg.Name      = Name;
		Cfg.ServerUrl = Url;
		Cfg.bEnabled  = true;
		return Cfg;
	}
END_DEFINE_SPEC(FMCPClientToolsetSubsystemSpec)

void FMCPClientToolsetSubsystemSpec::Define()
{
	using FSub = UMCPClientToolsetSubsystem;

	Describe(TEXT("ComputeRefreshActions"), [this]()
	{
		It(TEXT("registers a new enabled server absent from the live set"), [this]()
		{
			TArray<FMCPServerConfig> Desired = { MakeConfig(TEXT("A"), TEXT("http://a")) };
			TMap<FString, FMCPServerConfig> Live;

			FSub::FRefreshActions Actions = FSub::ComputeRefreshActions(Desired, Live);
			TestEqual(TEXT("nothing to unregister"), Actions.ToUnregister.Num(), 0);
			if (TestEqual(TEXT("one to register"), Actions.ToRegister.Num(), 1))
			{
				TestEqual(TEXT("registers A"), Actions.ToRegister[0].Name, TEXT("A"));
			}
		});

		It(TEXT("unregisters a live server dropped from settings"), [this]()
		{
			TArray<FMCPServerConfig> Desired;
			TMap<FString, FMCPServerConfig> Live = { { TEXT("A"), MakeConfig(TEXT("A"), TEXT("http://a")) } };

			FSub::FRefreshActions Actions = FSub::ComputeRefreshActions(Desired, Live);
			TestEqual(TEXT("nothing to register"), Actions.ToRegister.Num(), 0);
			if (TestEqual(TEXT("one to unregister"), Actions.ToUnregister.Num(), 1))
			{
				TestEqual(TEXT("unregisters A"), Actions.ToUnregister[0], TEXT("A"));
			}
		});

		It(TEXT("unregisters a live server disabled in settings, without re-registering"), [this]()
		{
			FMCPServerConfig Disabled = MakeConfig(TEXT("A"), TEXT("http://a"));
			Disabled.bEnabled = false;
			TArray<FMCPServerConfig> Desired = { Disabled };
			TMap<FString, FMCPServerConfig> Live = { { TEXT("A"), MakeConfig(TEXT("A"), TEXT("http://a")) } };

			FSub::FRefreshActions Actions = FSub::ComputeRefreshActions(Desired, Live);
			TestEqual(TEXT("one to unregister"),   Actions.ToUnregister.Num(), 1);
			TestEqual(TEXT("nothing to register"), Actions.ToRegister.Num(), 0);
		});

		It(TEXT("reconnects a server whose URL changed"), [this]()
		{
			TArray<FMCPServerConfig> Desired = { MakeConfig(TEXT("A"), TEXT("http://new")) };
			TMap<FString, FMCPServerConfig> Live = { { TEXT("A"), MakeConfig(TEXT("A"), TEXT("http://old")) } };

			FSub::FRefreshActions Actions = FSub::ComputeRefreshActions(Desired, Live);
			if (TestEqual(TEXT("one to unregister"), Actions.ToUnregister.Num(), 1) &&
				TestEqual(TEXT("one to register"),   Actions.ToRegister.Num(), 1))
			{
				TestEqual(TEXT("unregisters A"),        Actions.ToUnregister[0],          TEXT("A"));
				TestEqual(TEXT("re-registers new URL"), Actions.ToRegister[0].ServerUrl,  TEXT("http://new"));
			}
		});

		It(TEXT("reconnects a server whose OAuth callback port changed"), [this]()
		{
			FMCPServerConfig Old = MakeConfig(TEXT("A"), TEXT("http://a"));
			FMCPServerConfig New = Old;
			New.OAuthCallbackPort = 53682;
			TArray<FMCPServerConfig> Desired = { New };
			TMap<FString, FMCPServerConfig> Live = { { TEXT("A"), Old } };

			FSub::FRefreshActions Actions = FSub::ComputeRefreshActions(Desired, Live);
			TestEqual(TEXT("one to unregister"), Actions.ToUnregister.Num(), 1);
			TestEqual(TEXT("one to register"),   Actions.ToRegister.Num(), 1);
		});

		It(TEXT("leaves an unchanged server alone"), [this]()
		{
			TArray<FMCPServerConfig> Desired = { MakeConfig(TEXT("A"), TEXT("http://a")) };
			TMap<FString, FMCPServerConfig> Live = { { TEXT("A"), MakeConfig(TEXT("A"), TEXT("http://a")) } };

			FSub::FRefreshActions Actions = FSub::ComputeRefreshActions(Desired, Live);
			TestEqual(TEXT("no unregister"), Actions.ToUnregister.Num(), 0);
			TestEqual(TEXT("no register"),   Actions.ToRegister.Num(), 0);
		});

		It(TEXT("collapses duplicate desired names to a single registration"), [this]()
		{
			TArray<FMCPServerConfig> Desired =
			{
				MakeConfig(TEXT("A"), TEXT("http://a")),
				MakeConfig(TEXT("A"), TEXT("http://a2"))
			};
			TMap<FString, FMCPServerConfig> Live;

			FSub::FRefreshActions Actions = FSub::ComputeRefreshActions(Desired, Live);
			TestEqual(TEXT("one registration for the duplicate name"), Actions.ToRegister.Num(), 1);
		});
	});

	// -------------------------------------------------------------------------
	// The headline "always retry regardless of configured backoff" behavior, and the one
	// exception to it: an OAuth-authed connection stops relaunching the browser automatically
	// once it hits the attempt cap, since no amount of automatic retrying substitutes for the
	// human action OAuth actually needs.
	// -------------------------------------------------------------------------
	Describe(TEXT("ShouldScheduleRetryAfterFailure"), [this]()
	{
		It(TEXT("always retries a non-OAuth failure, regardless of attempt count"), [this]()
		{
			TestTrue(TEXT("0 attempts"), FSub::ShouldScheduleRetryAfterFailure(false, 0));
			TestTrue(TEXT("far past the OAuth cap"), FSub::ShouldScheduleRetryAfterFailure(false, 100));
		});

		It(TEXT("retries an OAuth failure while under the automatic-attempt cap"), [this]()
		{
			TestTrue(TEXT("under cap"), FSub::ShouldScheduleRetryAfterFailure(true, 0));
		});

		It(TEXT("stops an OAuth failure once the automatic-attempt cap is reached"), [this]()
		{
			TestFalse(TEXT("at cap"),
				FSub::ShouldScheduleRetryAfterFailure(true, FSub::MaxAutomaticOAuthAttempts));
			TestFalse(TEXT("past cap"),
				FSub::ShouldScheduleRetryAfterFailure(true, FSub::MaxAutomaticOAuthAttempts + 1));
		});
	});

	// -------------------------------------------------------------------------
	// Retry backoff. The first retry uses the configured interval; each subsequent
	// consecutive failure doubles it, clamped to MaxRetryBackoffSeconds - so a failing
	// browser OAuth flow settles to a slow reconnect cadence instead of respawning a tab
	// on a tight timer.
	// -------------------------------------------------------------------------
	Describe(TEXT("NextRetryDelay"), [this]()
	{
		It(TEXT("uses the configured interval for the first retry"), [this]()
		{
			TestEqual(TEXT("1 failure -> base"), FSub::NextRetryDelay(30.0f, 1), 30.0f);
		});

		It(TEXT("doubles on each subsequent consecutive failure"), [this]()
		{
			TestEqual(TEXT("2 failures -> 2x"), FSub::NextRetryDelay(30.0f, 2), 60.0f);
			TestEqual(TEXT("3 failures -> 4x"), FSub::NextRetryDelay(30.0f, 3), 120.0f);
		});

		It(TEXT("clamps the growth to the backoff ceiling"), [this]()
		{
			TestEqual(TEXT("many failures -> cap"),
				FSub::NextRetryDelay(30.0f, 20), FSub::MaxRetryBackoffSeconds);
		});

		It(TEXT("raises a zero/tiny configured interval to the floor"), [this]()
		{
			TestEqual(TEXT("0 -> floor"), FSub::NextRetryDelay(0.0f, 1), FSub::MinRetryDelaySeconds);
		});

		It(TEXT("treats a zero failure count as the first retry (no underflow)"), [this]()
		{
			TestEqual(TEXT("0 failures -> base"), FSub::NextRetryDelay(30.0f, 0), 30.0f);
		});
	});
}

#endif // WITH_DEV_AUTOMATION_TESTS
