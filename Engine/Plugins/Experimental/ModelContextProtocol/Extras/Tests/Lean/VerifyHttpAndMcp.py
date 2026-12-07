import argparse
import http.client
import json
import os
from contextlib import contextmanager
from pathlib import Path
import re
import subprocess
import sys
import tempfile
import time
from urllib.parse import urlsplit
from uuid import uuid4


SOURCE_DIRECTORY = Path(__file__).resolve().parent
LATEST_REVISION = "2026-07-28"
REVISIONS = ("2024-11-05", "2025-06-18", "2025-11-25", LATEST_REVISION)
LEGACY_STREAMABLE_REVISIONS = ("2025-06-18", "2025-11-25")
MODERN_LIST_REVISIONS = ("2025-11-25", LATEST_REVISION)
HTTP_TIMEOUT = 15
MODULES = (
    "Http/Rfc1945/Framing",
    "Http/Rfc3986/Components",
    "Http/Rfc3986/Authority",
    "Http/Rfc3986/AbsoluteUri",
    "Http/Rfc9110/SecureTarget",
    "Http/Rfc9110/ContentLength",
    "Http/Rfc9110/LengthLimits",
    "Http/Rfc9110/FieldSyntax",
    "Http/Rfc9110/TransferCoding",
    "Http/Rfc9110/Accept",
    "Http/Rfc9112/FieldLine",
    "Http/Rfc9110/ContentCoding",
    "Http/Rfc9111/CacheControl",
    "Http/Rfc9110/Connection",
    "Http/Rfc9110/TransferPreference",
    "Http/Rfc9110/ContentType",
    "Http/Rfc9112/HeaderSection",
    "Http/Rfc9112/Framing",
    "Http/Rfc9112/Chunked",
    "Http/Rfc9112/ChunkWire",
    "Http/Rfc9112/Persistence",
    "Http/Rfc9110/Upgrade",
    "Http/Rfc9112/RequestLine",
    "Http/Rfc9110/MethodDispatch",
    "Http/Rfc9110/Authentication",
    "Http/Rfc9112/StatusLine",
    "Http/Rfc9112/ResponseSequence",
    "Http/Rfc9110/Date",
    "Http/Rfc9111/Expires",
    "Http/Rfc9110/ResponseMetadata",
    "Http/Rfc9110/Preconditions",
    "Http/Rfc9110/Trailer",
    "Http/Rfc8297/EarlyHints",
    "Http/Rfc9112/RequestTarget",
    "Http/Rfc9110/Expect",
    "Http/Rfc9112/Completion",
    "Http/Rfc9110/RequestMetadata",
    "Http/Rfc1945/Request",
    "Http/Rfc1945/Response",
    "Rfc4648/Base64",
    "Mcp/Media",
    "Mcp/Initialization",
    "Mcp/JsonRpc",
    "Json/Rfc8259",
    "Mcp/JsonRpcEnvelope",
    "JsonSchema/Pattern",
    "JsonSchema/Validation",
    "Mcp/TraceParent",
    "Mcp/TraceState",
    "Whatwg/Utf8",
    "Mcp/Baggage",
    "Mcp/MetadataKeys",
    "Mcp/LegacyCancellation",
    "Mcp/LegacyHttpSession",
    "Mcp/HttpOrigin",
    "Mcp/LegacyLifecycle",
    "Mcp/LegacyInitializationFields",
    "Mcp/ProgressToken",
    "Mcp/ProgressNotification",
    "Mcp/LegacyProgress",
    "Mcp/Pagination",
    "Mcp/ToolsAndResources",
    "Mcp/StreamableHttp",
    "Mcp/SseWire",
    "Mcp/LegacyStreamableHttp",
    "Mcp/Revision2024_11_05/Lifecycle",
    "Mcp/Revision2025_06_18/Lifecycle",
    "Mcp/Revision2025_11_25/Lifecycle",
    "Mcp/Revision2026_07_28/Headers",
    "Mcp/Revision2026_07_28/ParameterHeaders",
    "Mcp/Revision2026_07_28/Metadata",
    "Mcp/Revision2026_07_28/Authorization",
    "Mcp/Revision2026_07_28/InputRequired",
    "Mcp/Revision2026_07_28/Progress",
    "Mcp/Revision2026_07_28/RequestIds",
    "Mcp/Revision2026_07_28/Versioning",
    "Mcp/Revision2026_07_28/StreamableHttp",
    "Mcp/Revision2026_07_28/TaskTimestamps",
    "Mcp/Revision2026_07_28/Tasks",
    "Mcp/Revision2026_07_28/Subscriptions",
    "Mcp/HttpReply",
    "Mcp/Revision2026_07_28/Caching",
    "Mcp/ResourceRead",
    "Mcp/Revision2026_07_28/Descriptors",
    "Mcp/Revision2026_07_28/Discovery",
    "Protocol",
)


class VerificationError(Exception):
    pass


class ArgumentParser(argparse.ArgumentParser):
    def error(self, message):
        self.print_usage(sys.stderr)
        self.exit(1, f"{self.prog}: error: {message}\n")


def integer(value):
    number = int(value)
    if not -2147483648 <= number <= 2147483647:
        raise argparse.ArgumentTypeError("expected a 32-bit signed integer")
    return number


def nonnegative_int(value):
    number = integer(value)
    if number < 0:
        raise argparse.ArgumentTypeError("expected a nonnegative integer")
    return number


def endpoint(value):
    try:
        address = urlsplit(value)
        if address.scheme in ("http", "https") and address.hostname and address.port != 0:
            return address
    except ValueError:
        pass
    raise argparse.ArgumentTypeError("expected an absolute HTTP or HTTPS URL")


def argument_parser():
    parser = ArgumentParser(description="Verify HTTP and MCP with Lean 4.19.0.", allow_abbrev=False)

    def add(name, **settings):
        option = re.sub(r"(?<=[a-z0-9])(?=[A-Z])", "-", name).lower()
        parser.add_argument(f"--{option}", f"-{name}", **settings)

    add("Lean", default="lean")
    add("DiscoveryEndpoint", type=endpoint)
    add("DiscoveryExpectNoLogging", action="store_true")
    add("TaskSubscriptionEndpoint", type=endpoint)
    add("HttpResponseCapture")
    add("HttpResponseRfc1945", action="store_true")
    add("ExpectedHttpStatus", type=integer, default=200)
    add("HttpRequestMethod", default="GET")
    add("HttpCaptureEndsAtClose", action="store_true")
    add("HttpOriginClock", type=str.lower, choices=("unspecified", "present", "absent"), default="unspecified")
    add("HttpFixedPastExpires")
    add("HttpEarliestOrigination")
    add("HttpClockedSystemExpires")
    add("HttpReferenceGetCapture")
    add("HttpReferenceEndsAtClose", action="store_true")
    add("HttpCheckHeadFieldParity", action="store_true")
    add("HttpHeadOmittableFields", nargs="*", default=[])
    add("HttpRequestCapture")
    add("McpListResponseCapture")
    add("McpListMethod", choices=("tools/list", "resources/list"))
    add("McpListRequestId")
    add("McpListProtocolVersion", choices=REVISIONS)
    add("McpToolOutputCapture")
    add("McpSubscriptionCapture")
    add("HttpRequestRfc1945", action="store_true")
    add("HttpRequestExpect", action="store_true")
    add("McpLegacySessionCapture")
    add("McpResourceReadCapture")
    add("McpProgressCapture")
    add("TaskSubscriptionCapture")
    add("TaskCancellationCapture")
    add("TaskRetentionCapture")
    add("HttpResponseRequestVersion")
    add("McpRequestRejectionCapture")
    add("McpHttpReplyRequestCapture")
    add("McpHttpReplyCapture")
    add("McpHttpInputRetryRequestCapture")
    add("McpHttpReplyRevision", choices=REVISIONS)
    add("McpHttpCheckSsePriming", action="store_true")
    add("McpHttpReplyExtensionResultType", nargs="*", default=[])
    add("McpHttpStandardHeaderRejection", action="store_true")
    add("McpHttpRequiredMetadataRejection", action="store_true")
    add("HttpExchangeRequestCapture")
    add("HttpExchangeResponseCapture")
    add("HttpExchangeEndsAtClose", action="store_true")
    add("HttpExchangeSequential", action="store_true")
    add("HttpExchangeMaximumEmptyConnectionMembers", type=nonnegative_int,
        help="Check request Connection fields as a recipient with this empty-member limit.")
    add("HttpExchangeCheckClose", action="store_true")
    add("HttpExchangeCheckCloseSignal", action="store_true")
    add("HttpExchangeCheckContentCoding", action="store_true")
    add("HttpExchangePreconditionReferenceCapture")
    add("HttpExchangePreconditionReceiptDate")
    add("HttpExchangeIfRangeDateStrength", choices=("strong", "weak"),
        help="Supply explicit If-Range date validator strength evidence from RFC 9110 Section 8.8.2.2.")
    add("ExpectedHttpExchangeStatuses", nargs="*", type=integer, default=[])
    add("OutputDirectory")
    add("HttpExpectReplyCapture")
    add("HttpHostRejectionReplyCapture")
    add("HttpUnresolvedAuthorityRejectionReplyCapture")
    add("HttpConnectTargetRejectionReplyCapture")
    add("HttpPlaintextSecureTargetReplyCapture")
    add("McpHttpVersionRejectionSupportedVersions", nargs="*", default=[])
    add("McpHttpInitializationMaximumVersion", choices=REVISIONS)
    add("McpHttpToolDescriptorCapture")
    add("McpHttpCheckToolInput", action="store_true")
    add("McpHttpExpectToolInputRejection", action="store_true")
    add("TaskSubscriptionCheckToolInput", action="store_true")
    add("TaskSubscriptionExpectToolInputRejection", action="store_true")
    add("McpHttpCheckTaskAdvertisement", action="store_true")
    add("McpHttpCheckServerInfo", action="store_true")
    add("McpHttpCheckClientInfo", action="store_true")
    add("McpHttpCheckOrigin", action="store_true")
    add("McpHttpAllowedOrigin", nargs="*", default=[])
    add("McpHttpExpectPreflightApproval", action="store_true")
    add("McpHttpExpectSessionNotFound", action="store_true")
    add("McpHttpExpectMissingSessionRejection", action="store_true")
    add("McpListCheckToolNames", action="store_true")
    add("McpListSensitiveParameters")
    add("McpToolCatalogueCapture")
    add("McpToolCatalogueRepeatCapture")
    add("McpToolCatalogueIndependenceDirectory")
    add("McpListCheckIconSizes", action="store_true")
    add("McpResourceCatalogueCapture")
    add("McpInvalidCursorCapture")
    add("HttpUpgradeRequestCapture")
    add("TaskCreationCapture")
    add("TaskAdmissionFailureCapture")
    add("HttpResponseExpectedAllow", nargs="*")
    add("McpHttpRequireUnqualifiedNoCache", action="store_true")
    add("McpHttpRequireSseBufferingDisabled", action="store_true")
    add("HttpResponseCheckConnectionOptions", action="store_true")
    add("HttpResponseCheckCacheRecommendations", action="store_true")
    add("McpRequestIdCapture")
    add("McpHttpExpectMethodNotFound", action="store_true")
    add("McpHttpRequireGracefulSubscriptionClose", action="store_true")
    add("McpHttpRequireSubscriptionCancellation", action="store_true")
    add("McpHttpExpectedLegacyListChanges", type=nonnegative_int)
    add("McpHttpLegacyCancellationCapture", nargs="*", default=[])
    add("TaskCancellationStartsTerminal", action="store_true")
    add("McpHttpCompareOriginTuples", action="store_true")
    add("McpLocalListenerLog")
    add("HttpDateWindow", nargs="*")
    add("McpToolOutputRequireTextMirror", action="store_true")
    add("HttpFixtureCaptureDirectory")
    add("McpFixtureCaptureDirectory")
    add("FixtureCase", action="append", default=[], help="Replay only this named fixture. Repeat to select more fixtures.")
    add("HttpTargetLimitReplyCapture")
    add("HttpMaximumTargetOctets", type=nonnegative_int)
    return parser

def validate_options(options):
    if options.fixture_case and not (options.http_fixture_capture_directory or options.mcp_fixture_capture_directory):
        raise VerificationError("--fixture-case requires an HTTP or MCP fixture capture directory.")
    if options.discovery_expect_no_logging and not options.discovery_endpoint:
        raise VerificationError("--discovery-expect-no-logging requires --discovery-endpoint.")
    if options.mcp_tool_output_require_text_mirror and not options.mcp_tool_output_capture:
        raise VerificationError("--mcp-tool-output-require-text-mirror requires --mcp-tool-output-capture.")
    if options.mcp_http_legacy_cancellation_capture and len(options.mcp_http_legacy_cancellation_capture) != 2:
        raise VerificationError("Supply the cancellation request and response files in that order.")
    if options.task_subscription_check_tool_input and not options.task_subscription_capture:
        raise VerificationError("--task-subscription-check-tool-input requires --task-subscription-capture.")
    if options.task_subscription_expect_tool_input_rejection and (
        not options.task_subscription_capture or options.task_subscription_check_tool_input
    ):
        raise VerificationError("Supply --task-subscription-capture alone when expecting task tool input rejection.")
    if options.task_cancellation_starts_terminal and not options.task_cancellation_capture:
        raise VerificationError("--task-cancellation-starts-terminal requires --task-cancellation-capture.")
    if options.mcp_http_check_tool_input and not options.mcp_http_tool_descriptor_capture:
        raise VerificationError("--mcp-http-check-tool-input requires --mcp-http-tool-descriptor-capture.")
    if options.mcp_http_expect_tool_input_rejection and (
        not options.mcp_http_tool_descriptor_capture or options.mcp_http_check_tool_input
    ):
        raise VerificationError("Supply --mcp-http-tool-descriptor-capture alone when expecting tool input rejection.")
    if (options.mcp_http_allowed_origin or options.mcp_http_compare_origin_tuples) and not options.mcp_http_check_origin:
        raise VerificationError("Origin settings require --mcp-http-check-origin.")
    if options.mcp_http_expect_preflight_approval and (
        not options.mcp_http_check_origin or not options.mcp_http_allowed_origin
    ):
        raise VerificationError("Preflight approval requires --mcp-http-check-origin and --mcp-http-allowed-origin.")

    other_reply_checks = any((
        options.mcp_http_reply_extension_result_type,
        options.mcp_http_standard_header_rejection,
        options.mcp_http_version_rejection_supported_versions,
        options.mcp_http_tool_descriptor_capture,
        options.mcp_http_check_task_advertisement,
    ))
    session_check = options.mcp_http_expect_session_not_found or options.mcp_http_expect_missing_session_rejection
    complete_reply = all((
        options.mcp_http_reply_request_capture, options.mcp_http_reply_capture, options.mcp_http_reply_revision
    ))
    if options.mcp_http_check_origin and other_reply_checks:
        raise VerificationError("Use --mcp-http-check-origin without other MCP reply checks.")
    if (options.mcp_http_input_retry_request_capture or options.mcp_http_required_metadata_rejection) and (
        not complete_reply or options.mcp_http_reply_revision != LATEST_REVISION
    ):
        raise VerificationError("An input retry or metadata rejection requires both HTTP captures and MCP 2026-07-28.")
    if session_check and (
        (options.mcp_http_expect_session_not_found and options.mcp_http_expect_missing_session_rejection)
        or options.mcp_http_reply_revision not in LEGACY_STREAMABLE_REVISIONS
        or options.mcp_http_check_origin
        or other_reply_checks
    ):
        raise VerificationError("Use one session check for a 2025 Streamable HTTP capture without other reply options.")
    if not complete_reply and any((
        options.mcp_http_reply_capture,
        options.mcp_http_reply_request_capture,
        options.mcp_http_reply_revision,
        other_reply_checks,
        options.mcp_http_initialization_maximum_version,
        options.mcp_http_check_server_info,
        options.mcp_http_check_client_info,
        options.mcp_http_check_origin,
        session_check,
        options.mcp_http_check_sse_priming,
        options.mcp_http_require_unqualified_no_cache,
        options.mcp_http_require_sse_buffering_disabled,
        options.mcp_http_expect_method_not_found,
        options.mcp_http_require_graceful_subscription_close,
        options.mcp_http_require_subscription_cancellation,
        options.mcp_http_expected_legacy_list_changes is not None,
        options.mcp_http_legacy_cancellation_capture,
    )):
        raise VerificationError(
            "Supply --mcp-http-reply-capture, --mcp-http-reply-request-capture, and --mcp-http-reply-revision together."
        )
    if options.mcp_http_tool_descriptor_capture and (
        options.mcp_http_standard_header_rejection or options.mcp_http_version_rejection_supported_versions
    ):
        raise VerificationError("A tool descriptor capture requires a tools/call exchange without a header rejection option.")
    if options.mcp_http_version_rejection_supported_versions and (
        options.mcp_http_reply_revision not in LEGACY_STREAMABLE_REVISIONS
        or options.mcp_http_standard_header_rejection
        or options.mcp_http_reply_extension_result_type
    ):
        raise VerificationError("Use version header rejection for a 2025 Streamable HTTP capture without other reply options.")

    if not options.http_response_capture and any((
        options.http_response_rfc1945,
        options.http_reference_get_capture,
        options.http_response_request_version,
        options.http_response_check_connection_options,
        options.http_response_check_cache_recommendations,
    )):
        raise VerificationError("These HTTP response options require --http-response-capture.")
    if (options.http_check_head_field_parity or options.http_head_omittable_fields) and (
        not options.http_check_head_field_parity
        or not options.http_reference_get_capture
        or options.http_request_method != "HEAD"
    ):
        raise VerificationError("Use --http-check-head-field-parity with a HEAD response and --http-reference-get-capture.")
    if options.http_response_expected_allow is not None and (
        not options.http_response_capture or options.expected_http_status != 405 or options.http_reference_get_capture
    ):
        raise VerificationError("Checking Allow requires an HTTP 405 response capture without a GET reference capture.")
    if options.http_upgrade_request_capture and (
        not options.http_response_capture
        or options.expected_http_status != 101
        or options.http_reference_get_capture
        or options.http_response_request_version
    ):
        raise VerificationError("Use --http-upgrade-request-capture with an HTTP 101 response capture and the request method.")
    if options.http_origin_clock != "unspecified" and not (
        options.http_response_capture or options.http_exchange_response_capture
    ):
        raise VerificationError("--http-origin-clock requires an HTTP response or exchange response capture.")
    if options.http_fixed_past_expires or options.http_earliest_origination or options.http_clocked_system_expires:
        if not options.http_response_capture or options.http_origin_clock != "absent":
            raise VerificationError("Expires evidence requires --http-response-capture and --http-origin-clock absent.")
        if (options.http_fixed_past_expires or options.http_earliest_origination) and (
            not options.http_fixed_past_expires or not options.http_earliest_origination or options.http_clocked_system_expires
        ):
            raise VerificationError("Supply both fixed Expires bounds or supply --http-clocked-system-expires.")
    if options.http_date_window is not None and (
        not options.http_response_capture or len(options.http_date_window) != 2 or options.http_origin_clock == "absent"
    ):
        raise VerificationError("--http-date-window requires an HTTP response, an origin clock, and two IMF-fixdate bounds.")
    if any((
        options.http_exchange_request_capture,
        options.http_exchange_response_capture,
        options.http_exchange_ends_at_close,
        options.http_exchange_sequential,
        options.http_exchange_maximum_empty_connection_members is not None,
        options.http_exchange_check_close,
        options.http_exchange_check_close_signal,
        options.http_exchange_check_content_coding,
        options.http_exchange_precondition_reference_capture,
        options.expected_http_exchange_statuses,
    )) and not (options.http_exchange_request_capture and options.http_exchange_response_capture):
        raise VerificationError("Supply --http-exchange-request-capture and --http-exchange-response-capture together.")
    if options.http_exchange_precondition_receipt_date is not None and (
        not options.http_exchange_precondition_receipt_date or not options.http_exchange_precondition_reference_capture
    ):
        raise VerificationError("The precondition receipt date requires an IMF-fixdate and a precondition reference capture.")
    if options.http_exchange_if_range_date_strength is not None and not options.http_exchange_precondition_reference_capture:
        raise VerificationError("If-Range date strength requires a precondition reference capture.")
    if options.http_request_rfc1945 and not options.http_request_capture:
        raise VerificationError("--http-request-rfc1945 requires --http-request-capture.")
    if options.http_request_expect and (not options.http_request_capture or options.http_request_rfc1945):
        raise VerificationError("Use --http-request-expect with --http-request-capture and without --http-request-rfc1945.")
    if options.http_expect_reply_capture and not options.http_request_expect:
        raise VerificationError("--http-expect-reply-capture requires --http-request-capture and --http-request-expect.")
    if options.http_host_rejection_reply_capture and (
        not options.http_request_capture or options.http_request_rfc1945 or options.http_request_expect
    ):
        raise VerificationError("Host rejection requires --http-request-capture without other HTTP request modes.")
    if options.http_unresolved_authority_rejection_reply_capture and (
        not options.http_request_capture or options.http_request_rfc1945 or options.http_request_expect
        or options.http_host_rejection_reply_capture or options.http_connect_target_rejection_reply_capture
        or options.http_plaintext_secure_target_reply_capture or options.http_target_limit_reply_capture
    ):
        raise VerificationError("Unresolved authority rejection requires --http-request-capture without other HTTP request modes.")
    if options.http_connect_target_rejection_reply_capture and (
        not options.http_request_capture or options.http_request_rfc1945 or options.http_request_expect
        or options.http_host_rejection_reply_capture or options.http_target_limit_reply_capture
    ):
        raise VerificationError("CONNECT target rejection requires --http-request-capture without other HTTP request modes.")
    if options.http_plaintext_secure_target_reply_capture and (
        not options.http_request_capture or options.http_request_rfc1945 or options.http_request_expect
        or options.http_host_rejection_reply_capture or options.http_connect_target_rejection_reply_capture
        or options.http_target_limit_reply_capture
    ):
        raise VerificationError("Plaintext HTTPS target rejection requires --http-request-capture without other HTTP request modes.")
    if (options.http_target_limit_reply_capture or options.http_maximum_target_octets is not None) and (
        not options.http_target_limit_reply_capture
        or options.http_maximum_target_octets is None
        or not options.http_request_capture
        or options.http_request_rfc1945
        or options.http_request_expect
        or options.http_host_rejection_reply_capture
    ):
        raise VerificationError("Target length rejection requires a target limit, a request and a reply without other request modes.")

    version = options.mcp_list_protocol_version or LATEST_REVISION
    if options.mcp_list_sensitive_parameters and (
        not options.mcp_list_response_capture or options.mcp_list_method != "tools/list" or version != LATEST_REVISION
    ):
        raise VerificationError("Sensitive parameters require a tools/list response capture for MCP 2026-07-28.")
    if options.mcp_tool_catalogue_repeat_capture and (
        not options.mcp_tool_catalogue_capture or version != LATEST_REVISION
    ):
        raise VerificationError("A repeat catalogue requires --mcp-tool-catalogue-capture for MCP 2026-07-28.")
    if options.mcp_tool_catalogue_independence_directory and version != LATEST_REVISION:
        raise VerificationError("The tool catalogue independence check requires MCP 2026-07-28.")
    catalogue = (
        options.mcp_tool_catalogue_capture or options.mcp_resource_catalogue_capture or options.mcp_invalid_cursor_capture
        or options.mcp_tool_catalogue_independence_directory
    )
    single_page = any((
        options.mcp_list_response_capture, options.mcp_list_method, options.mcp_list_check_tool_names,
        options.mcp_list_check_icon_sizes, options.mcp_list_request_id is not None,
    ))
    if catalogue and single_page:
        raise VerificationError("Use catalogue and invalid cursor captures without the single page options.")
    if not catalogue and (single_page or options.mcp_list_protocol_version) and (
        not options.mcp_list_response_capture or not options.mcp_list_method or options.mcp_list_request_id is None
    ):
        raise VerificationError("Supply --mcp-list-response-capture, --mcp-list-method, and --mcp-list-request-id together.")
    if options.mcp_list_check_tool_names and (
        options.mcp_list_method != "tools/list" or version not in MODERN_LIST_REVISIONS
    ):
        raise VerificationError("Checking tool names requires tools/list in MCP 2025-11-25 or 2026-07-28.")
    if options.mcp_list_check_icon_sizes and version not in MODERN_LIST_REVISIONS:
        raise VerificationError("Checking icon sizes requires MCP 2025-11-25 or 2026-07-28.")

def fixture_cases(http_directory, mcp_directory):
    def exchange(directory, name, checker, *arguments, required=()):
        request = directory / f"{name}.request.bin"
        response = directory / f"{name}.response.bin"
        return name, checker, (request, response, *arguments), (request, response, *required)

    if http_directory:
        directory = Path(http_directory)
        checker = "CheckHttpExchange"
        ordinary = {
            "http-response-fields": 200,
            "http-multipart-reference": 200,
            "http-options": 200,
            "http-options-content": 200,
            "http-options-asterisk": 404,
            "http-connect": 404,
            "http-trace": 200,
            "http-reference-get": 200,
            "http-reference-head": 200,
            "http-reference-not-modified": 304,
            "http-precedence-reference": 200,
        }
        for name, status in ordinary.items():
            yield exchange(directory, name, checker, "open", status)
        get_reference = directory / "http-reference-get.response.bin"
        for name, status, method in (("http-reference-head", 200, "HEAD"), ("http-reference-not-modified", 304, "GET")):
            response = directory / f"{name}.response.bin"
            yield (
                f"{name}-metadata",
                "CheckHttpResponse",
                (response, status, method, "open", "unspecified", get_reference, "open"),
                (response, get_reference),
            )
        for name, body in (("http-header-dispatch", "complete"), ("http-request-fields-http10-expect", "request-payload")):
            if any(directory.glob(f"{name}.*.bin")):
                yield exchange(directory, name, checker, "open", "expected-body", body, "origin-clock", "present", 200)
        if any(directory.glob("http-head-read-error*.*.bin")):
            for name, method in (("http-head-read-error", "HEAD"), ("http-head-read-error-get-control", "GET")):
                request = directory / f"{name}.request.bin"
                response = directory / f"{name}.response.bin"
                yield name, "CheckHttpRequest", (request, "content-length-rejection", method, response), (request, response)
        for name in ("http-chunk-http10-transfer-coding", "http-request-coding-nonfinal"):
            if any(directory.glob(f"{name}.*.bin")):
                request = directory / f"{name}.request.bin"
                response = directory / f"{name}.response.bin"
                yield name, "CheckHttpRequest", (request, "transfer-coding-rejection", response), (request, response)
        response_fields = directory / "http-response-fields.response.bin"
        yield (
            "http-response-connection-options",
            "CheckHttpResponse",
            (response_fields, 200, "GET", "open", "unspecified", "check-connection-options"),
            (response_fields,),
        )
        if any(directory.glob("http-connect-*.bin")):
            for name in ("http-connect-empty-port", "http-connect-port-out-of-range"):
                request = directory / f"{name}.request.bin"
                response = directory / f"{name}.response.bin"
                yield name, "CheckHttpRequest", (request, "connect-target-rejection", response), (request, response)
        root_targets = ("http-origin-root", "http-absolute-empty-path", "http-absolute-root")
        if any(directory.glob("http-absolute-empty-path.*.bin")) or any(directory.glob("http-absolute-root.*.bin")):
            for name in root_targets:
                yield exchange(directory, name, checker, "open", "expected-body", "/\nend\n", 200)
        unresolved_authority = ("http-origin-empty-host", "http-origin-no-host", "http-asterisk-empty-host")
        if any((directory / f"{name}.{kind}.bin").is_file() for name in unresolved_authority for kind in ("request", "response")):
            for name in unresolved_authority:
                request = directory / f"{name}.request.bin"
                response = directory / f"{name}.response.bin"
                yield name, "CheckHttpRequest", (request, "unresolved-authority-rejection", response), (request, response)
        for mode in ("secure-target-plaintext", "unsupported-target-scheme"):
            name = f"http-{mode}"
            if any(directory.glob(f"{name}.*.bin")):
                request = directory / f"{name}.request.bin"
                response = directory / f"{name}.response.bin"
                yield name, "CheckHttpRequest", (request, mode, response), (request, response)
        if any(directory.glob("http-declined-*.bin")):
            for name in ("http-declined-tunnel", "http-declined-upgrade"):
                yield exchange(directory, name, checker, "open", 500)
        if any(directory.glob("http-rejected-*-status.*.bin")):
            for name in ("http-rejected-unset-status", "http-rejected-out-of-range-status"):
                yield exchange(directory, name, checker, "open", 500)
        if any(directory.glob("http-upgrade-required*.*.bin")):
            yield exchange(directory, "http-upgrade-required", checker, "open", 426)
            for name in ("http-upgrade-required-missing", "http-upgrade-required-malformed"):
                yield exchange(directory, name, checker, "open", 500)
        name = "http-replaced-invalid-date"
        if any(directory.glob(f"{name}.*.bin")):
            yield exchange(directory, name, checker, "open", "origin-clock", "present", 200)
        name = "http-rejected-duplicate-etag"
        if any(directory.glob(f"{name}.*.bin")):
            yield exchange(directory, name, checker, "open", 500)
        else:
            yield exchange(directory, "http-duplicate-etag", checker, "open", "expect-repeated-etag", 200)
        yield exchange(directory, "http-uri-query", checker, "open", "expected-body", "3\nvalue&part%2F\na?b\n%\nend\n", 200)
        name = "http-uri-query-raw-utf8"
        if any(directory.glob(f"{name}.*.bin")):
            request = directory / f"{name}.request.bin"
            response = directory / f"{name}.response.bin"
            yield name, "CheckHttpRequest", (request, "request-line-rejection", response), (request, response)
        yield exchange(directory, "http-reset-content", checker, "open", "sequential", 205, 200)
        if any(directory.glob("http-handler-close*.bin")):
            yield exchange(directory, "http-handler-close-control", checker, "closed", 200, 200)
            yield exchange(directory, "http-handler-close", checker, "closed", "check-server-close-with-pending-request", 200)
        name = "http-handler-interim-close"
        if any(directory.glob(f"{name}.*.bin")):
            yield exchange(directory, name, checker, "closed", "check-server-interim-close-with-pending-request", 200)
        name = "http-handler-deferred-close"
        if any(directory.glob(f"{name}.*.bin")):
            yield exchange(directory, name, checker, "closed", "check-server-deferred-close-with-pending-request", "expected-body", "first", 200)

        ranges = {
            "http-multipart-ranges": 206,
            "http-coalesced-range": 206,
            "http-if-range-current": 206,
            "http-if-range-stale": 200,
            "http-range-unsatisfied": 416,
            "http-range-unsatisfied-if-range-current": 416,
            "http-range-unsatisfied-if-range-stale": 200,
        }
        preconditions = {
            "http-precedence-ims-only": 304,
            "http-precedence-ius-only": 412,
            "http-precedence-inm-match-over-ims": 304,
            "http-precedence-inm-nomatch-over-ims": 200,
            "http-precedence-im-nomatch-over-ius": 412,
            "http-precedence-im-match-over-ius": 200,
        }
        for cases, reference_name in ((ranges, "http-multipart-reference"), (preconditions, "http-precedence-reference")):
            reference = directory / f"{reference_name}.response.bin"
            for name, status in cases.items():
                yield exchange(directory, name, checker, "open", "precondition-reference", reference, status, required=(reference,))

    if mcp_directory:
        directory = Path(mcp_directory)
        checker = "CheckMcpHttpReply"
        method_cases = (("mcp-get", "GET"), ("mcp-options", "OPTIONS"))
        if any(any(directory.glob(f"{name}{suffix}.*.bin"))
               for name, _ in method_cases for suffix in ("", "-precondition")):
            for name, method in method_cases:
                conditional = f"{name}-precondition"
                captures = tuple(directory / f"{prefix}.{side}.bin"
                                 for prefix in (name, conditional) for side in ("request", "response"))
                yield conditional, "CheckMcpMethodPair", (method, *captures), captures
        if any(directory.glob("initialization-*-offer-*.bin")):
            for maximum in REVISIONS[:-1]:
                for offer in (*REVISIONS, "2099-01-01"):
                    selected = offer if offer <= maximum else maximum
                    yield exchange(directory, f"initialization-{maximum}-offer-{offer}", checker,
                                   selected, "closed", "initialization-maximum-version", maximum)
        if any(directory.glob("post-envelope-*.bin")):
            for revision in REVISIONS[1:-1]:
                for suffix in ("request", "batch", "notification", "response"):
                    yield exchange(directory, f"post-envelope-{revision}-{suffix}", checker, revision, "closed")
            for suffix in ("request", "batch", "notification", "rejected-notification"):
                yield exchange(directory, f"post-envelope-modern-{suffix}", checker, LATEST_REVISION, "closed")
            for suffix in ("result", "error"):
                yield exchange(directory, f"post-envelope-modern-{suffix}", "CheckHttpExchange", "closed", 400)
        for name in ("subscription-modal", "subscription-slow-task", "progress-first", "progress-second"):
            yield exchange(directory, name, checker, LATEST_REVISION, "open", "require-sse-buffering-disabled")
        for name in ("resource-page-1", "resource-page-2", "resource-page-3"):
            yield exchange(directory, name, checker, LATEST_REVISION, "open")
        resource_prefix = f"resource-annotations-{LATEST_REVISION}"
        if any(directory.glob(f"{resource_prefix}-discover.*.bin")):
            yield exchange(directory, f"{resource_prefix}-discover", checker,
                           LATEST_REVISION, "closed", "resources-advertisement")
            yield exchange(directory, f"{resource_prefix}-tool", checker,
                           LATEST_REVISION, "closed", "embedded-resource")
        yield exchange(directory, "shutdown", checker, LATEST_REVISION, "open", "require-graceful-subscription-close")
        for revision in REVISIONS:
            for suffix in ("binary", "failed"):
                yield exchange(directory, f"resource-{revision}-{suffix}", checker, revision, "open")
        if any(directory.glob("provider-input-*.bin")):
            for revision in REVISIONS[:-1]:
                prefix = f"provider-input-{revision}"
                listed_tool = (directory / f"{prefix}-list.request.bin", directory / f"{prefix}-list.response.bin")
                yield exchange(directory, f"{prefix}-list", checker, revision, "closed")
                yield exchange(directory, f"{prefix}-valid", checker, revision, "closed",
                               "tool-input", "tool-list", *listed_tool, required=listed_tool)
                yield exchange(directory, f"{prefix}-invalid", checker, revision, "closed",
                               "tool-input-rejection", "tool-list", *listed_tool, required=listed_tool)
        listed_tool = (directory / "annotation-list.request.bin", directory / "annotation-list.response.bin")
        yield exchange(directory, "annotation-match", checker, LATEST_REVISION, "open",
                       "tool-input", "tool-list", *listed_tool, required=listed_tool)
        yield exchange(directory, "annotation-invalid-arguments", checker, LATEST_REVISION, "open",
                       "tool-input-rejection", "tool-list", *listed_tool, required=listed_tool)
        yield exchange(directory, "annotation-opaque-origin", checker, LATEST_REVISION, "open",
                       "require-origin-rejection", "origin-tuple-policy", "http://localhost", "http://127.0.0.1", "http://[::1]")
        task_replies = {
            "task-error-direct": "internal-error",
            "task-error-start": "handle",
            "task-error-poll": "failed",
            "task-error-cancel": "ack",
            "task-error-poll-again": "failed",
            "task-cancel-start": "handle",
            "task-cancel-before": "working",
            "task-missing-capability-get": "missing-capability",
            "task-missing-capability-update": "missing-capability",
            "task-missing-capability-cancel": "missing-capability",
            "task-missing-capability-listen": "missing-capability",
            "task-missing-capability-after": "working",
            "task-update-unknown-input": "ack",
            "task-update-after": "working",
            "task-cancel-request": "ack",
            "task-cancel-repeat": "ack",
            "task-cancel-working": "working",
            "task-cancel-completed": "completed",
            "task-queued-start": "handle",
            "task-queued-before": "working",
            "task-queued-cancel": "ack",
            "task-queued-poll": "cancelled",
            "task-queued-poll-again": "cancelled",
        }
        for name, result in task_replies.items():
            arguments = [LATEST_REVISION, "open", "task-fixture-reply", result]
            if result == "handle":
                arguments.append("task")
            yield exchange(directory, name, checker, *arguments)
        path = directory / "task-admission.json"
        yield "task-admission", "CheckTaskRetention", (path, "admission-failure"), (path,)


def replay_fixtures(run_checker, options):
    cases = list(fixture_cases(options.http_fixture_capture_directory, options.mcp_fixture_capture_directory))
    if options.fixture_case:
        selected = set(options.fixture_case)
        unknown = selected.difference(name for name, *_ in cases)
        if unknown:
            raise VerificationError(f"Unknown fixture cases for the supplied captures: {', '.join(sorted(unknown))}.")
        cases = [case for case in cases if case[0] in selected]
    failed = missing = 0
    for name, checker, arguments, paths in cases:
        print(f"Replay {name}", flush=True)
        missing_files = [str(path) for path in paths if not path.is_file()]
        if missing_files:
            print(f"Missing {name}: {', '.join(missing_files)}", flush=True)
            missing += 1
        elif run_checker(checker, *arguments):
            print(f"Failed {name}", flush=True)
            failed += 1
    passed = len(cases) - failed - missing
    print(f"Unreal fixture replay: {passed} passed, {failed} failed, {missing} missing ({len(cases)} checks).", flush=True)
    if failed or missing:
        raise VerificationError("Unreal fixture replay failed.")


def connection_end(closed):
    return "closed" if closed else "open"


def http_request_arguments(options):
    arguments = [options.http_request_capture]
    if options.http_request_rfc1945:
        arguments.append("rfc1945")
    if options.http_request_expect:
        arguments.append("expect")
    if options.http_expect_reply_capture:
        arguments.append(options.http_expect_reply_capture)
    if options.http_host_rejection_reply_capture:
        arguments.extend(("host-rejection", options.http_host_rejection_reply_capture))
    if options.http_unresolved_authority_rejection_reply_capture:
        arguments.extend(("unresolved-authority-rejection", options.http_unresolved_authority_rejection_reply_capture))
    if options.http_connect_target_rejection_reply_capture:
        arguments.extend(("connect-target-rejection", options.http_connect_target_rejection_reply_capture))
    if options.http_plaintext_secure_target_reply_capture:
        arguments.extend(("secure-target-plaintext", options.http_plaintext_secure_target_reply_capture))
    if options.http_target_limit_reply_capture:
        arguments.extend(("target-length-rejection", options.http_maximum_target_octets, options.http_target_limit_reply_capture))
    return arguments


def http_response_arguments(options):
    arguments = [
        options.http_response_capture, options.expected_http_status, options.http_request_method,
        connection_end(options.http_capture_ends_at_close), options.http_origin_clock,
    ]
    if options.http_response_rfc1945:
        arguments.append("rfc1945")
    if options.http_response_check_connection_options:
        arguments.append("check-connection-options")
    if options.http_response_check_cache_recommendations:
        arguments.append("check-cache-recommendations")
    if options.http_fixed_past_expires:
        arguments.extend(("expires-fixed-past", options.http_fixed_past_expires, options.http_earliest_origination))
    if options.http_clocked_system_expires:
        arguments.extend(("expires-assigned-by-clocked-system", options.http_clocked_system_expires))
    if options.http_date_window:
        arguments.extend(("date-window", *options.http_date_window))
    if options.http_response_request_version:
        arguments.extend(("request-version", options.http_response_request_version))
    if options.http_reference_get_capture:
        arguments.extend((options.http_reference_get_capture, connection_end(options.http_reference_ends_at_close)))
        if options.http_check_head_field_parity:
            arguments.extend(("head-field-parity", *options.http_head_omittable_fields))
    if options.http_upgrade_request_capture:
        arguments.extend(("upgrade-request", options.http_upgrade_request_capture))
    if options.http_response_expected_allow is not None:
        arguments.extend(("expected-allow", *options.http_response_expected_allow))
    return arguments


def http_exchange_arguments(options):
    arguments = [
        options.http_exchange_request_capture, options.http_exchange_response_capture,
        connection_end(options.http_exchange_ends_at_close),
    ]
    if options.http_exchange_sequential:
        arguments.append("sequential")
    if options.http_exchange_maximum_empty_connection_members is not None:
        arguments.extend(("received-connection", options.http_exchange_maximum_empty_connection_members))
    for enabled, argument in (
        (options.http_exchange_check_close, "check-close"),
        (options.http_exchange_check_close_signal, "check-close-signal"),
        (options.http_exchange_check_content_coding, "check-content-coding"),
    ):
        if enabled:
            arguments.append(argument)
    if options.http_origin_clock != "unspecified":
        arguments.extend(("origin-clock", options.http_origin_clock))
    if options.http_exchange_precondition_reference_capture:
        if options.http_reference_ends_at_close:
            arguments.append("reference-ends-at-close")
        arguments.extend(("precondition-reference", options.http_exchange_precondition_reference_capture))
        if options.http_exchange_precondition_receipt_date:
            arguments.extend(("precondition-receipt-date", options.http_exchange_precondition_receipt_date))
        if options.http_exchange_if_range_date_strength:
            arguments.extend(("if-range-date-strength", options.http_exchange_if_range_date_strength))
    arguments.extend(options.expected_http_exchange_statuses)
    return arguments


def mcp_reply_arguments(options):
    arguments = [
        options.mcp_http_reply_request_capture, options.mcp_http_reply_capture, options.mcp_http_reply_revision,
        connection_end(options.http_capture_ends_at_close),
    ]
    checks = []
    if options.mcp_http_check_server_info:
        checks.append("server-info")
    if options.mcp_http_check_client_info:
        checks.append("client-info")
    if options.mcp_http_legacy_cancellation_capture:
        checks.extend(("legacy-cancelled", *options.mcp_http_legacy_cancellation_capture))
    if options.mcp_http_expected_legacy_list_changes is not None:
        checks.extend(("legacy-list-changes", options.mcp_http_expected_legacy_list_changes))
    for enabled, check in (
        (options.mcp_http_require_graceful_subscription_close, "require-graceful-subscription-close"),
        (options.mcp_http_require_subscription_cancellation, "require-subscription-cancellation"),
        (options.mcp_http_expect_method_not_found, "method-not-found"),
        (options.mcp_http_require_unqualified_no_cache, "require-unqualified-no-cache"),
        (options.mcp_http_require_sse_buffering_disabled, "require-sse-buffering-disabled"),
        (options.mcp_http_check_sse_priming, "sse-priming"),
        (options.mcp_http_expect_session_not_found, "session-not-found"),
        (options.mcp_http_expect_missing_session_rejection, "missing-session-rejection"),
    ):
        if enabled:
            checks.append(check)
    if options.mcp_http_check_origin:
        if options.mcp_http_expect_preflight_approval:
            checks.append("preflight-approval")
        policy = "origin-tuple-policy" if options.mcp_http_compare_origin_tuples else "origin-policy"
        checks.extend((policy, *options.mcp_http_allowed_origin))
    for enabled, check in (
        (options.mcp_http_check_task_advertisement, "task-advertisement"),
        (options.mcp_http_standard_header_rejection, "standard-header-rejection"),
        (options.mcp_http_required_metadata_rejection, "required-metadata-rejection"),
    ):
        if enabled:
            checks.append(check)
    if options.mcp_http_version_rejection_supported_versions:
        checks.extend(("version-header-rejection", *options.mcp_http_version_rejection_supported_versions))
    if options.mcp_http_tool_descriptor_capture:
        if options.mcp_http_check_tool_input:
            checks.append("tool-input")
        if options.mcp_http_expect_tool_input_rejection:
            checks.append("tool-input-rejection")
        checks.extend(("tool-descriptor", options.mcp_http_tool_descriptor_capture))
    checks.extend(options.mcp_http_reply_extension_result_type)
    if options.mcp_http_initialization_maximum_version:
        if checks:
            raise VerificationError("Use --mcp-http-initialization-maximum-version without other MCP reply options.")
        checks.extend(("initialization-maximum-version", options.mcp_http_initialization_maximum_version))
    if options.mcp_http_input_retry_request_capture:
        if checks:
            raise VerificationError("Use --mcp-http-input-retry-request-capture without other MCP reply options.")
        checks.extend(("input-retry", options.mcp_http_input_retry_request_capture))
    return arguments + checks

@contextmanager
def post(address, method, body, name=None, *, content_type="application/json"):
    connection_type = http.client.HTTPSConnection if address.scheme == "https" else http.client.HTTPConnection
    connection = connection_type(address.hostname, address.port, timeout=HTTP_TIMEOUT)
    target = address.path or "/"
    if address.query:
        target += f"?{address.query}"
    headers = {
        "Accept": "application/json, text/event-stream",
        "Content-Type": content_type,
        "MCP-Protocol-Version": LATEST_REVISION,
        "Mcp-Method": method,
    }
    if name:
        headers["Mcp-Name"] = name
    deadline = time.monotonic() + HTTP_TIMEOUT
    try:
        connection.connect()
        transport = connection.sock
        transport.settimeout(remaining_time(deadline))
        connection.request("POST", target, body.encode("utf-8"), headers)
        transport.settimeout(remaining_time(deadline))
        with connection.getresponse() as response:
            yield response, transport, deadline
    finally:
        connection.close()


def remaining_time(deadline):
    remaining = deadline - time.monotonic()
    if remaining <= 0:
        raise TimeoutError(f"The HTTP probe exceeded {HTTP_TIMEOUT} seconds.")
    return remaining


def response_chunks(response, transport, deadline):
    while not response.isclosed():
        transport.settimeout(remaining_time(deadline))
        chunk = response.read1(65536)
        if not chunk:
            return
        yield chunk


def sse_lines(chunks):
    pending = b""
    skip_line_feed = False
    first = True
    for chunk in chunks:
        if skip_line_feed:
            chunk = chunk.removeprefix(b"\n")
        if not chunk:
            continue
        lines = re.split(rb"\r\n|\r|\n", pending + chunk)
        pending = lines.pop()
        skip_line_feed = chunk.endswith(b"\r")
        for line in lines:
            yield line.decode("utf-8-sig" if first else "utf-8")
            first = False


def mcp_request(method, request_id, parameters, capabilities):
    metadata = {
        "io.modelcontextprotocol/protocolVersion": LATEST_REVISION,
        "io.modelcontextprotocol/clientCapabilities": capabilities,
    }
    return json.dumps({
        "jsonrpc": "2.0", "id": request_id, "method": method,
        "params": {**parameters, "_meta": metadata},
    }, separators=(",", ":"))


def discovery_capture(address, output):
    method = "server/discover"
    request_id = "lean-discovery"
    request = mcp_request(method, request_id, {}, {})
    path = output / "DiscoveryResponse.body"
    with post(address, method, request) as (response, transport, deadline):
        with path.open("wb") as capture:
            for chunk in response_chunks(response, transport, deadline):
                capture.write(chunk)
        if response.status != 200:
            raise VerificationError(f"Discovery returned HTTP {response.status}. See {path}.")
        content_type = response.headers.get_content_type()
        if content_type not in ("application/json", "text/event-stream"):
            raise VerificationError(f"Unexpected discovery content type {content_type!r}.")
    return path, content_type, request_id, LATEST_REVISION


def subscription_frames(address, request):
    frames = []
    data_lines = []
    with post(address, "subscriptions/listen", request, content_type="application/json; charset=utf-8") as (response, transport, deadline):
        if response.status != 200 or response.headers.get_content_type() != "text/event-stream":
            raise VerificationError("Expected HTTP 200 and text/event-stream for the task subscription.")
        for line in sse_lines(response_chunks(response, transport, deadline)):
            if line.startswith("data:"):
                data_lines.append(line[5:].removeprefix(" "))
            elif line == "" and data_lines:
                frame = "\n".join(data_lines)
                frames.append(frame)
                data_lines.clear()
                message = json.loads(frame)
                if message.get("method") == "notifications/tasks" and message.get("params", {}).get("status") in (
                    "completed", "failed", "cancelled"
                ):
                    return frames
    raise VerificationError("The subscription closed before the terminal task status.")


def task_subscription_capture(address, path):
    prefix = f"lean-task-{uuid4().hex}"
    extension = {"extensions": {"io.modelcontextprotocol/tasks": {}}}

    def request_body(method, suffix, parameters, capabilities):
        return mcp_request(method, f"{prefix}-{suffix}", parameters, capabilities)

    def invoke(method, name, body, expected=None):
        with post(address, method, body, name) as (response, transport, deadline):
            status = response.status
            body = b"".join(response_chunks(response, transport, deadline)).decode("utf-8-sig")
        if expected is not None and status != expected:
            raise VerificationError(f"{method} returned HTTP {status}. Expected {expected}.")
        return status, body

    def operation(method, suffix, parameters, capabilities):
        body = request_body(method, suffix, parameters, capabilities)
        status, response = invoke(method, parameters["taskId"], body)
        return {"request": body, "status": status, "response": response}

    tool = "list_toolsets"
    call_parameters = {"name": tool, "arguments": {}}
    start_body = request_body("tools/call", "start", call_parameters, extension)
    _, start = invoke("tools/call", tool, start_body, 200)
    handle = json.loads(start).get("result")
    if not isinstance(handle, dict) or handle.get("resultType") != "task":
        raise VerificationError(f"Expected {tool} to return a task handle.")
    task_id = handle.get("taskId")
    if not isinstance(task_id, str) or not task_id:
        raise VerificationError("Expected a nonempty task ID.")

    parameters = {"taskId": task_id}
    filter_parameters = {"notifications": {"taskIds": [task_id]}}
    listen_body = request_body("subscriptions/listen", "listen", filter_parameters, extension)
    frames = subscription_frames(address, listen_body)
    poll_body = request_body("tasks/get", "poll", parameters, extension)
    _, poll = invoke("tasks/get", task_id, poll_body, 200)
    direct_body = request_body("tools/call", "direct", call_parameters, {})
    _, direct = invoke("tools/call", tool, direct_body, 200)
    rejected_body = request_body("subscriptions/listen", "no-capability", filter_parameters, {})
    _, rejected = invoke("subscriptions/listen", None, rejected_body, 400)

    operations = [
        operation("tasks/update", "update", {**parameters, "inputResponses": {"unissued": {"roots": []}}}, extension),
        operation("tasks/update", "update-malformed", {**parameters, "inputResponses": []}, extension),
        operation("tasks/update", "update-missing", parameters, extension),
        operation("tasks/cancel", "cancel", parameters, extension),
    ]
    for method in ("tasks/get", "tasks/update", "tasks/cancel"):
        operation_parameters = {**parameters, "inputResponses": {}} if method == "tasks/update" else parameters
        operations.append(operation(method, f"{method}-no-capability", operation_parameters, {}))
        unknown = {**operation_parameters, "taskId": f"{prefix}-unknown-task"}
        operations.append(operation(method, f"{method}-unknown", unknown, extension))

    final_body = request_body("tasks/get", "final-poll", parameters, extension)
    _, final = invoke("tasks/get", task_id, final_body, 200)
    path.write_text(json.dumps({
        "requestPrefix": prefix,
        "startRequest": start_body,
        "start": start,
        "listen": listen_body,
        "frames": frames,
        "pollRequest": poll_body,
        "poll": poll,
        "rejected": rejected,
        "operations": operations,
        "finalPoll": final,
        "directToolCall": {"request": direct_body, "response": direct},
    }, indent=2) + "\n", encoding="utf-8")


def run_verification(options, output):
    environment = dict(os.environ, LEAN_PATH=str(output))

    def run_lean(*arguments):
        return subprocess.run(
            [options.lean, f"--root={SOURCE_DIRECTORY}", *map(str, arguments)],
            env=environment,
            check=False,
        ).returncode

    def run_checker(checker, *arguments):
        return run_lean("--run", SOURCE_DIRECTORY / f"{checker}.lean", *arguments)

    def verify(checker, *arguments):
        if run_checker(checker, *arguments):
            raise VerificationError(f"{checker} rejected {arguments[0]}.")

    for module in MODULES:
        artifact = output / f"{module}.olean"
        artifact.parent.mkdir(parents=True, exist_ok=True)
        if run_lean("-o", artifact, SOURCE_DIRECTORY / f"{module}.lean"):
            raise VerificationError(f"Lean could not check {module}.")
    if run_lean(SOURCE_DIRECTORY / "Checks.lean"):
        raise VerificationError("Lean example checks failed.")

    if options.http_fixture_capture_directory or options.mcp_fixture_capture_directory:
        replay_fixtures(run_checker, options)
    if options.mcp_local_listener_log:
        verify("CheckMcpLocalListeners", options.mcp_local_listener_log)
    version = options.mcp_list_protocol_version or LATEST_REVISION
    if options.mcp_list_response_capture:
        arguments = [options.mcp_list_response_capture, options.mcp_list_method, options.mcp_list_request_id, version]
        if options.mcp_list_sensitive_parameters:
            arguments.extend(("sensitive-parameters", options.mcp_list_sensitive_parameters))
        if options.mcp_list_check_tool_names:
            arguments.append("tool-names")
        if options.mcp_list_check_icon_sizes:
            arguments.append("icon-sizes")
        verify("CheckMcpListResponse", *arguments)
    if options.mcp_tool_catalogue_capture:
        repeat = [options.mcp_tool_catalogue_repeat_capture] if options.mcp_tool_catalogue_repeat_capture else []
        verify("CheckMcpListResponse", "tool-catalogue", options.mcp_tool_catalogue_capture, version, *repeat)
    if options.mcp_tool_catalogue_independence_directory:
        verify("CheckMcpListResponse", "tool-catalogue-independence", options.mcp_tool_catalogue_independence_directory)
    if options.mcp_resource_catalogue_capture:
        verify("CheckMcpListResponse", "resource-catalogue", options.mcp_resource_catalogue_capture, version)
    if options.mcp_invalid_cursor_capture:
        verify("CheckMcpListResponse", "invalid-cursor", options.mcp_invalid_cursor_capture, version)
    if options.mcp_tool_output_capture:
        arguments = [options.mcp_tool_output_capture]
        if options.mcp_tool_output_require_text_mirror:
            arguments.append("text-mirror")
        verify("CheckMcpToolOutput", *arguments)
    for capture, checker in (
        (options.mcp_subscription_capture, "CheckMcpSubscription"),
        (options.mcp_legacy_session_capture, "CheckMcpLegacySession"),
        (options.mcp_resource_read_capture, "CheckMcpResourceRead"),
        (options.mcp_request_rejection_capture, "CheckMcpRequestRejection"),
    ):
        if capture:
            verify(checker, capture)
    if options.task_subscription_capture:
        arguments = [options.task_subscription_capture]
        if options.task_subscription_check_tool_input:
            arguments.append("tool-input")
        if options.task_subscription_expect_tool_input_rejection:
            arguments.append("tool-input-rejection")
        verify("CheckTaskSubscription", *arguments)
    if options.task_cancellation_capture:
        arguments = ["terminal"] if options.task_cancellation_starts_terminal else []
        verify("CheckTaskCancellation", options.task_cancellation_capture, *arguments)
    if options.mcp_progress_capture:
        verify("CheckMcpProgress", options.mcp_progress_capture)
    if options.mcp_request_id_capture:
        verify("CheckMcpRequestIds", options.mcp_request_id_capture)
    if options.task_creation_capture:
        verify("CheckTaskRetention", options.task_creation_capture, "creation")
    if options.task_admission_failure_capture:
        verify("CheckTaskRetention", options.task_admission_failure_capture, "admission-failure")
    if options.task_retention_capture:
        verify("CheckTaskRetention", options.task_retention_capture)
    if options.http_request_capture:
        verify("CheckHttpRequest", *http_request_arguments(options))
    if options.mcp_http_reply_capture:
        verify("CheckMcpHttpReply", *mcp_reply_arguments(options))
    if options.http_response_capture:
        verify("CheckHttpResponse", *http_response_arguments(options))
    if options.http_exchange_request_capture:
        verify("CheckHttpExchange", *http_exchange_arguments(options))
    if options.discovery_endpoint:
        arguments = discovery_capture(options.discovery_endpoint, output)
        if options.discovery_expect_no_logging:
            arguments += ("omit-logging",)
        verify("CheckDiscovery", *arguments)
    if options.task_subscription_endpoint:
        path = output / "TaskSubscriptionCapture.json"
        task_subscription_capture(options.task_subscription_endpoint, path)
        verify("CheckTaskSubscription", path)


def main():
    options = argument_parser().parse_args()
    try:
        validate_options(options)
        if options.output_directory:
            output = Path(options.output_directory).resolve()
            output.mkdir(parents=True, exist_ok=True)
        else:
            output = Path(tempfile.mkdtemp(prefix="lean-protocol-verification-"))
        print(f"Lean output directory is {output}", flush=True)
        run_verification(options, output)
    except (VerificationError, OSError, ValueError, http.client.HTTPException) as error:
        print(f"Verification failed. {error}", file=sys.stderr)
        return 1
    return 0


if __name__ == "__main__":
    sys.exit(main())




