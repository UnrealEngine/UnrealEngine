WebTests
--------------------

This is a collection of tests for web features like http, websocket, ssl etc.

# Running the Tests

## Start the test server (NOTE: for TEST PURPOSE ONLY, not production ready)

Two server options are available. Both listen on HTTP port 8000 and WebSocket port 8001.

### Option A: C++ server (recommended — no Python required)

Windows:
	In ../WebTestsServerCpp folder:
		> runserver.bat

Mac/Linux:
	In ../WebTestsServerCpp folder:
		> sh runserver.sh

### Option B: Python server (Django Channels / Daphne)

Windows:
	In ../WebTestsServerPy folder:
		> runserver.bat

Mac/Linux:
	In ../WebTestsServerPy folder:
		> sh runserver.sh

## Run the tests from VS:
	Set `WebTests` as the startup project and set Solution Configuration to `Development`.
	If running tests on other devices, pass in the ip as command line args, after extra args AT THE END, like: "--extra-args --web_server_ip=your.pc.ip.address --log"
	Compile and debug

## Compile and run the tests from command line:
To compile:
	.\Engine\Build\BatchFiles\RunUBT.bat WebTests Win64 Development -Progress

To compile for any other platform, replace "Win64" in the param

It uses Catch2 test framework, so in order to run with specific case or tag, pass the filter as first param, for example:
	.\Engine\Binaries\Win64\WebTests\WebTests.exe "Get domain of url can work well"
	.\Engine\Binaries\Win64\WebTests\WebTests.exe "[WebSockets]"
	.\Engine\Binaries\Win64\WebTests\WebTests.exe "[HTTP]"

# SSL tests

The `[SSL]` cases in Private/TestSsl.cpp check TLS certificate validation of the Http and WebSockets clients with peer verification on. They need the C++ server (Option A); against the Python server they skip.

## Server side
WebTestsServerCpp generates a test root CA on first start and keeps it under its Saved dir (Saved/WebTestsServerCpp/Certs/, or -ssl_ca_dir=<dir>); it is never checked in. Intermediate and leaf certificates are generated on every start, with IP and DNS subject alternative names for every local adapter address, 127.0.0.1, ::1 and localhost.
Each scenario has its own TLS port, starting at -ssl_base_port= (default 8443): valid, wrong_host, expired, not_yet_valid, self_signed, untrusted_ca, missing_intermediate, tls12_only, tls13_only, legacy_tls. Each port serves both https:// and wss://.
	-ssl_san=<a,b,...>   Extra subject alternative names; pass the address the device uses, e.g. the --web_server_ip value, when it is not a local adapter address (NAT, VPN)
	-ssl_disable         Do not start the TLS ports
If another process already listens on one of the ports, that scenario is published as port 0 and its cases skip (every case when it is the valid port); pick a free range with -ssl_base_port=.

The root, the public key pins and the ports are published at http://<ip>:8000/webtests/ssltests/info, and the root alone at http://<ip>:8000/webtests/ssltests/ca.pem.

## Client side
Before the first test, WebTests fetches the info and writes WebTests/Ssl/TestRoot.pem and WebTests/Ssl/Bundle.pem under the user settings dir (FPlatformProcess::UserSettingsDir()), then sets [SSL] DebuggingCertificatePath and (non-shipping) [SSL] OverrideCertificateBundlePath to them. Nothing has to be installed on the device for libcurl based Http and for wss.
	-ssl_test_info_file=<path>   Read the info JSON from a file deployed with the build instead of fetching it

Run only the SSL cases:
	.\Engine\Binaries\Win64\WebTests\WebTests.exe "[SSL]" --extra-args --web_server_ip=your.pc.ip.address

## Http backends which only use the OS trust store (e.g. Mac, iOS)
These backends ignore the roots of the SSL module, so the https cases which need a trusted test root skip by default, including the hostname, date, missing intermediate and legacy TLS cases (without the root every chain fails as untrusted, which would prove nothing about them); the self-signed, unknown CA and port mix-up cases and the wss cases still run. To run them, install the persisted root in the OS trust store of the device and pass -ssl_http_test_root_in_os_store=true:
	Mac:            sudo security add-trusted-cert -d -r trustRoot -k /Library/Keychains/System.keychain ca.pem
	iOS simulator:  xcrun simctl keychain booted add-root-cert ca.pem
	iOS device:     install ca.pem as a profile, then enable it in Settings > General > About > Certificate Trust Settings
where ca.pem is downloaded from http://<ip>:8000/webtests/ssltests/ca.pem. The root persists across server restarts, so this is needed once per device.
The root is a TEST ONLY CA that can sign any name, and its key (root.key under the server's Saved/WebTestsServerCpp/Certs) is readable by whoever can read that directory. Install it only on test devices, and remove it when done (Mac: sudo security delete-certificate -c "UE WebTests Root CA (TEST ONLY)" /Library/Keychains/System.keychain; iOS: delete the profile). Deleting the Certs directory makes the server generate a new root.

## Platform capabilities
TestSsl.cpp gates cases on WEBTESTS_SSL_* macros (HTTP_TRUSTS_TEST_ROOT, HTTP_SUPPORTS_PINNING, HTTP_SUPPORTS_TLS13, WSS_TRUSTS_TEST_ROOT, WSS_SUPPORTS_PINNING, WSS_DATE_CHECK_RELIABLE, WSS_REJECTS_LEGACY_TLS). Their defaults follow the backends the Http and WebSockets modules were built with:
	Http: on only for libcurl on the OpenSSL of the SSL module (WITH_SSL). libcurl on a platform TLS stack and native Http stacks default to off.
	wss:  on only for libwebsockets on the OpenSSL of the SSL module. Other WebSockets backends and libwebsockets on a platform TLS stack default to off.
A platform extension can set any of them through PrivateDefinitions in its WebTests Build.cs once verified.
A platform which builds both libwebsockets and WinHttp, and picks one when its websockets manager starts up, names the console variable holding that choice in WEBTESTS_WSS_LIBWEBSOCKETS_SELECTOR_CVAR (a string literal, true for libwebsockets), so the wss cases which depend on libwebsockets skip when WinHttp was picked.
A platform whose own TLS layer under libwebsockets logs more LogWebSockets warnings when it rejects a server certificate lists their texts in WEBTESTS_WSS_TLS_FAILURE_WARNINGS (comma separated string literals), so the wss negative cases expect them instead of letting them reach the output.
WEBTESTS_SSL_TEST_ROOT_NEEDS_READABLE_BUNDLE=1 is for a platform whose certificate manager uses fallback roots only when the certificate files gave none: the test root is then installed only next to a readable bundle, and the cases which need it skip otherwise.
Two hidden cases show how the libwebsockets backend handles a failed handshake (it can stall until the deadline instead of reporting an error): run them with "[SslDiagnostics]".

# Adding new test cases in WebTestsServerPy (Python):
	Add/change the code in ./WebTestsServerPy, most likely in httptests/urls.py and httptests/views.py, and save. Code will be reloaded if the web server is running.
	For more info about how to code in Django, see https://docs.djangoproject.com/en/

# Adding new test cases in WebTestsServerCpp (C++):

After editing either file below, rebuild WebTestsServerCpp and restart the server.

## New WebSocket route (WebTestsServerCpp/Private/WebTestsWebSocketServer.cpp)

Add a new `else if` branch in the `OnMessage` handler inside `StartWebSocketServer()`:

	else if (Path.EndsWith(TEXT("/your_route/")))
	{
	    // echo with modification:
	    Conn->SendText(FString::Printf(TEXT("pong: %s"), *Msg));
	    // or close the connection:
	    // Conn->Close(1000);
	}

The path matches the URL the client connects to, e.g. ws://localhost:8001/webtests/websocketstests/your_route/

## New HTTP route (WebTestsServerCpp/Private/WebTestsHttpServer.cpp)

1. Write a handler function above StartHttpServer():

	static bool HandleYourRoute(const FHttpServerRequest& Request, const FHttpResultCallback& OnComplete)
	{
	    LogRequest(Request, 200);
	    OnComplete(JsonResponse(TEXT("{\"ok\":true}")));
	    return true;
	}

2. Register it in StartHttpServer() with Router->BindRoute:

	Router->BindRoute(FHttpPath(TEXT("/webtests/httptests/your_route")),
	    EVerb::VERB_GET,
	    FHttpRequestHandler::CreateStatic(&HandleYourRoute));

Use :param_name segments for path parameters (e.g. /your_route/:id/); read them with Request.PathParams.Find(TEXT("id")).
Query parameters are in Request.QueryParams.
