// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System;
using System.Collections.Generic;
using System.Globalization;
using System.Linq;
using System.Net.Http;
using System.Security.Cryptography;
using System.Text;
using System.Threading;
using System.Threading.Tasks;

namespace UnrealBuildTool
{
	/// <summary>
	/// AWS Signature Version 4 for the Query APIs UBA Cloud calls (EC2, STS), with .NET's HttpClient and HMACSHA256 only, so
	/// UBT takes no AWS SDK dependency. Secrets are revealed only to the HMAC; nothing here logs.
	/// </summary>
	static class AwsSigV4
	{
		/// <summary>Lowercase hex SHA-256 of the bytes.</summary>
		public static string Sha256Hex(byte[] data) => Convert.ToHexStringLower(SHA256.HashData(data));

		static byte[] Hmac(byte[] key, string data) => HMACSHA256.HashData(key, Encoding.UTF8.GetBytes(data));

		/// <summary>RFC 3986 encoding as SigV4 wants it (unreserved characters kept, everything else %XX uppercase).</summary>
		public static string UriEncode(string value)
		{
			StringBuilder sb = new();
			foreach (byte b in Encoding.UTF8.GetBytes(value))
			{
				char c = (char)b;
				if (c is >= 'A' and <= 'Z' or >= 'a' and <= 'z' or >= '0' and <= '9' or '-' or '_' or '.' or '~')
				{
					sb.Append(c);
				}
				else
				{
					sb.Append('%').Append(((int)b).ToString("X2", CultureInfo.InvariantCulture));
				}
			}
			return sb.ToString();
		}

		/// <summary>The form body of a Query API call, parameters sorted by name.</summary>
		public static string FormBody(IEnumerable<KeyValuePair<string, string>> parameters)
			=> String.Join("&", parameters.OrderBy(p => p.Key, StringComparer.Ordinal).Select(p => $"{UriEncode(p.Key)}={UriEncode(p.Value)}"));

		/// <summary>
		/// The Authorization header value (and the headers it signs) for a POST of `body` to https://`host`/ at `now`.
		/// Exposed for the AWS test vectors.
		/// </summary>
		public static (string Authorization, string AmzDate, string PayloadHash) Sign(string host, string region, string service, string body,
			string accessKeyId, UbaCloudSecret secretAccessKey, UbaCloudSecret? sessionToken, DateTime nowUtc)
		{
			string amzDate = nowUtc.ToString("yyyyMMdd'T'HHmmss'Z'", CultureInfo.InvariantCulture);
			string date = nowUtc.ToString("yyyyMMdd", CultureInfo.InvariantCulture);
			string payloadHash = Sha256Hex(Encoding.UTF8.GetBytes(body));

			SortedDictionary<string, string> headers = new(StringComparer.Ordinal)
			{
				["content-type"] = "application/x-www-form-urlencoded; charset=utf-8",
				["host"] = host,
				["x-amz-date"] = amzDate,
			};
			if (sessionToken != null && !sessionToken.IsEmpty)
			{
				headers["x-amz-security-token"] = sessionToken.Reveal();
			}
			string canonicalHeaders = String.Concat(headers.Select(h => $"{h.Key}:{h.Value.Trim()}\n"));
			string signedHeaders = String.Join(";", headers.Keys);
			string canonicalRequest = $"POST\n/\n\n{canonicalHeaders}\n{signedHeaders}\n{payloadHash}";
			string scope = $"{date}/{region}/{service}/aws4_request";
			string stringToSign = $"AWS4-HMAC-SHA256\n{amzDate}\n{scope}\n{Sha256Hex(Encoding.UTF8.GetBytes(canonicalRequest))}";

			byte[] key = Hmac(Encoding.UTF8.GetBytes("AWS4" + secretAccessKey.Reveal()), date);
			key = Hmac(key, region);
			key = Hmac(key, service);
			key = Hmac(key, "aws4_request");
			string signature = Convert.ToHexStringLower(Hmac(key, stringToSign));
			return ($"AWS4-HMAC-SHA256 Credential={accessKeyId}/{scope}, SignedHeaders={signedHeaders}, Signature={signature}", amzDate, payloadHash);
		}

		static byte[] SigningKey(UbaCloudSecret secret, string date, string region, string service)
		{
			byte[] key = Hmac(Encoding.UTF8.GetBytes("AWS4" + secret.Reveal()), date);
			key = Hmac(key, region);
			key = Hmac(key, service);
			return Hmac(key, "aws4_request");
		}

		/// <summary>Canonical URI of a path: every segment URI-encoded, slashes kept (S3 style: no double encoding).</summary>
		public static string CanonicalPath(string path) => String.Join("/", path.Split('/').Select(UriEncode));

		/// <summary>
		/// Sign a general request (S3 objects, the image bake): headers to add (x-amz-date, x-amz-content-sha256,
		/// Authorization, and the session token if any). `host` includes the port when not the default.
		/// </summary>
		public static Dictionary<string, string> SignRequest(string method, string host, string path, string query, string region, string service,
			byte[] payload, UbaCloudAwsCredentials credentials, DateTime nowUtc)
		{
			string amzDate = nowUtc.ToString("yyyyMMdd'T'HHmmss'Z'", CultureInfo.InvariantCulture);
			string date = nowUtc.ToString("yyyyMMdd", CultureInfo.InvariantCulture);
			string payloadHash = Sha256Hex(payload);
			SortedDictionary<string, string> headers = new(StringComparer.Ordinal) { ["host"] = host, ["x-amz-content-sha256"] = payloadHash, ["x-amz-date"] = amzDate };
			if (credentials.SessionToken != null && !credentials.SessionToken.IsEmpty)
			{
				headers["x-amz-security-token"] = credentials.SessionToken.Reveal();
			}
			string canonicalHeaders = String.Concat(headers.Select(h => $"{h.Key}:{h.Value.Trim()}\n"));
			string signedHeaders = String.Join(";", headers.Keys);
			string canonicalRequest = $"{method}\n{CanonicalPath(path)}\n{query}\n{canonicalHeaders}\n{signedHeaders}\n{payloadHash}";
			string scope = $"{date}/{region}/{service}/aws4_request";
			string stringToSign = $"AWS4-HMAC-SHA256\n{amzDate}\n{scope}\n{Sha256Hex(Encoding.UTF8.GetBytes(canonicalRequest))}";
			string signature = Convert.ToHexStringLower(Hmac(SigningKey(credentials.SecretAccessKey, date, region, service), stringToSign));
			Dictionary<string, string> result = new(StringComparer.OrdinalIgnoreCase)
			{
				["x-amz-date"] = amzDate,
				["x-amz-content-sha256"] = payloadHash,
				["Authorization"] = $"AWS4-HMAC-SHA256 Credential={credentials.AccessKeyId}/{scope}, SignedHeaders={signedHeaders}, Signature={signature}",
			};
			if (headers.TryGetValue("x-amz-security-token", out string? token))
			{
				result["x-amz-security-token"] = token;
			}
			return result;
		}

		/// <summary>
		/// A presigned GET URL (query-string SigV4, UNSIGNED-PAYLOAD) that is valid for `expiresSeconds`: how the image builder
		/// downloads the UBA binaries without any credential of its own.
		/// </summary>
		public static string Presign(string scheme, string host, string path, string region, string service, UbaCloudAwsCredentials credentials,
			int expiresSeconds, DateTime nowUtc)
		{
			string amzDate = nowUtc.ToString("yyyyMMdd'T'HHmmss'Z'", CultureInfo.InvariantCulture);
			string date = nowUtc.ToString("yyyyMMdd", CultureInfo.InvariantCulture);
			string scope = $"{date}/{region}/{service}/aws4_request";
			SortedDictionary<string, string> query = new(StringComparer.Ordinal)
			{
				["X-Amz-Algorithm"] = "AWS4-HMAC-SHA256",
				["X-Amz-Credential"] = $"{credentials.AccessKeyId}/{scope}",
				["X-Amz-Date"] = amzDate,
				["X-Amz-Expires"] = expiresSeconds.ToString(CultureInfo.InvariantCulture),
				["X-Amz-SignedHeaders"] = "host",
			};
			if (credentials.SessionToken != null && !credentials.SessionToken.IsEmpty)
			{
				query["X-Amz-Security-Token"] = credentials.SessionToken.Reveal();
			}
			string canonicalQuery = String.Join("&", query.Select(q => $"{UriEncode(q.Key)}={UriEncode(q.Value)}"));
			string canonicalRequest = $"GET\n{CanonicalPath(path)}\n{canonicalQuery}\nhost:{host}\n\nhost\nUNSIGNED-PAYLOAD";
			string stringToSign = $"AWS4-HMAC-SHA256\n{amzDate}\n{scope}\n{Sha256Hex(Encoding.UTF8.GetBytes(canonicalRequest))}";
			string signature = Convert.ToHexStringLower(Hmac(SigningKey(credentials.SecretAccessKey, date, region, service), stringToSign));
			string url = $"{scheme}://{host}{CanonicalPath(path)}?{canonicalQuery}&X-Amz-Signature={signature}";
			UbaCloudRedactor.Register(url); // a presigned URL grants access: never log it
			return url;
		}

		/// <summary>POST a signed Query API call; returns (status, response text). The response text never holds the secret.</summary>
		public static async Task<(int Status, string Body)> PostAsync(HttpClient http, string endpoint, string region, string service,
			IEnumerable<KeyValuePair<string, string>> parameters, UbaCloudAwsCredentials credentials, CancellationToken cancellationToken)
		{
			Uri uri = new(endpoint);
			string body = FormBody(parameters);
			(string authorization, string amzDate, string _) = Sign(uri.Host, region, service, body, credentials.AccessKeyId, credentials.SecretAccessKey, credentials.SessionToken, DateTime.UtcNow);
			using HttpRequestMessage request = new(HttpMethod.Post, uri);
			request.Content = new StringContent(body, Encoding.UTF8, "application/x-www-form-urlencoded");
			request.Content.Headers.ContentType!.CharSet = "utf-8";
			request.Headers.TryAddWithoutValidation("X-Amz-Date", amzDate);
			request.Headers.TryAddWithoutValidation("Authorization", authorization);
			if (credentials.SessionToken != null && !credentials.SessionToken.IsEmpty)
			{
				request.Headers.TryAddWithoutValidation("X-Amz-Security-Token", credentials.SessionToken.Reveal());
			}
			using HttpResponseMessage response = await http.SendAsync(request, cancellationToken);
			string text = await response.Content.ReadAsStringAsync(cancellationToken);
			return ((int)response.StatusCode, UbaCloudRedactor.Redact(text));
		}
	}
}
