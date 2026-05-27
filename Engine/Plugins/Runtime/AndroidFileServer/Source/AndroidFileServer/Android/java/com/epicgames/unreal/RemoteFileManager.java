// Copyright Epic Games, Inc. All Rights Reserved.

package com.epicgames.unreal;

import android.app.DownloadManager;
import android.util.Log;

import java.io.ByteArrayInputStream;
import java.io.ByteArrayOutputStream;
import java.io.BufferedInputStream;
import java.io.BufferedOutputStream;
import java.io.BufferedReader;
import java.io.BufferedWriter;
import java.io.File;
import java.io.FileReader;
import java.io.FileOutputStream;
import java.io.InterruptedIOException;
import java.io.IOException;
import java.io.InputStream;
import java.io.InputStreamReader;
import java.io.OutputStream;
import java.io.PrintWriter;
import java.net.InetAddress;
import java.net.InetSocketAddress;
import java.net.NetworkInterface;
import java.nio.ByteBuffer;
import java.nio.ByteOrder;
import java.nio.channels.FileChannel;
import java.nio.channels.AsynchronousFileChannel;
import java.util.concurrent.ExecutorService;
import java.util.concurrent.Executors;
import java.util.concurrent.Future;
import java.nio.charset.StandardCharsets;
import java.nio.file.FileVisitResult;
import java.nio.file.FileVisitor;
import java.nio.file.Files;
import java.nio.file.FileAlreadyExistsException;
import java.nio.file.NoSuchFileException;
import java.nio.file.Path;
import java.nio.file.Paths;
import java.nio.file.SimpleFileVisitor;
import java.nio.file.StandardCopyOption;
import java.nio.file.StandardOpenOption;
import java.nio.file.attribute.BasicFileAttributes;
import java.nio.file.attribute.PosixFilePermission;
import java.nio.file.attribute.PosixFilePermissions;
import java.util.ArrayList;
import java.util.Collections;
import java.util.HashMap;
import java.util.List;
import java.util.Map;
import java.util.Set;
import java.util.zip.GZIPInputStream;
import java.util.zip.GZIPOutputStream;
//import org.brotli.dec.BrotliInputStream; // loaded via reflection in CreateBrotliInputStream
                                            // so the file compiles in build environments that
                                            // don't ship the brotli-dec Maven artifact.
//import org.brotli.enc.BrotliOutputStream; // no Maven artifact yet; Brotli encode deferred
import java.lang.reflect.Constructor;
import android.os.Build;

import java.net.ServerSocket;
import java.net.Socket;
import java.net.SocketException;

public class RemoteFileManager implements Runnable
{
	private String TAG = "UEFS";
	private static final int SERVER_VERSION = 105;
	private static final int ACCEPT_TIMEOUT = 2000;		// milliseconds

	private static final int MAX_OVERFLOW_FILES = 32;

	private static final int Command_Terminate = 0;
	private static final int Command_Close = 1;
	private static final int Command_Info = 2;
	private static final int Command_Query = 3;
	private static final int Command_GetProp = 4;
	private static final int Command_SetBaseDir = 5;

	private static final int Command_DirExists = 10;
	private static final int Command_DirList = 11;
	private static final int Command_DirListFlat = 12;
	private static final int Command_DirCreate = 13;
	private static final int Command_DirDelete = 14;
	private static final int Command_DirDeleteRecurse = 15;

	private static final int Command_FileExists = 20;
	private static final int Command_FileDelete = 21;
	private static final int Command_FileCopy = 22;
	private static final int Command_FileMove = 23;
	private static final int Command_FileRead = 24;
	private static final int Command_FileWrite = 25;
	private static final int Command_FileWriteCompressed = 26;
	private static final int Command_FileWriteHandshake = 27;
	private static final int Command_FileReadCompressed = 28;
	private static final int Command_FileWriteNull = 29;
	private static final int Command_QueryStorage = 30;
	private static final int Command_SetMTime = 31;
	private static final int Command_FileWriteCompressedHandshake = 32;

	private String externalPackageDir;
	private String internalPackageDir;
	private String externalStorageDir;

	private String obbPackageDir;
	private String unrealPackageDir;
	private String projectPackageDir;
	private String enginePackageDir;
	private String gamePackageDir;
	private String logsPackageDir;
	private String savedPackageDir;
	private String logfile;
	private String commandfile;
	private String mainobb;
	private String patchobb;

	private String packageName;
	private int versionCode;
	private String projectName;
	private String engineVersion;
	private String unrealGame;

	private boolean bIsShipping = false;
	private boolean bPublicLogs = false;
	private int ClientVersion = 100;

	private HashMap<String, String> replacements;
	private String LastBaseDir = "";

	private static final int FILE_BUFFERSIZE = 65536 * 16;
	private static final int READ_BUFFERSIZE = 65536;
	private static final long BUFFER_IDLE_RELEASE_MS = 5L * 60 * 1000;
	private byte[] TransferBuffer = null;
	private byte[] DecompBuffer = null;
	private byte[] ReadBuffer = null;
	private long LastBufferUseMs = 0;

	private boolean bLocalConnection;
	private int serverPort;
	private String ipAddress;

	//	private InputStream inputStream;
//	private OutputStream outputStream;
	private BufferedInputStream inputStream;
	private BufferedOutputStream outputStream;
	private long dataRemaining;
	private boolean ioException;

	public RemoteFileManager(boolean bLocal, int port, String internal, String external, String storage, String obbdir, String intcache, String extcache, String PackageName,
							 int VersionCode, String ProjectName, String EngineVersion, boolean IsShipping, boolean PublicLogs)
	{
		TAG = bLocal ? "UEFS" : "UEFSW";

		ipAddress = getIPAddress(false);
		bLocalConnection = bLocal;
		serverPort = port;

		externalPackageDir = external + "/";
		internalPackageDir = internal + "/";
		externalStorageDir = storage + "/";
		packageName = PackageName;
		versionCode = VersionCode;
		String versionString = "" + versionCode;

		boolean bIsUE4 = EngineVersion.startsWith("4.");
		projectName = ProjectName;
		engineVersion = EngineVersion;
		unrealGame = bIsUE4 ? "UE4Game/" : "UnrealGame/";
		bIsShipping = IsShipping;
		bPublicLogs = PublicLogs;

		obbPackageDir = obbdir + "/";
		mainobb = obbPackageDir + "main." + versionString + "." + packageName + ".obb";
		patchobb = obbPackageDir + "patch." + versionString + "." + packageName + ".obb";

		unrealPackageDir = (bIsShipping ? internalPackageDir : externalPackageDir) + unrealGame;
		projectPackageDir = unrealPackageDir + projectName + "/";
		enginePackageDir = projectPackageDir + "Engine/";
		gamePackageDir = projectPackageDir + projectName + "/";
		savedPackageDir = gamePackageDir + "Saved/";
		logsPackageDir = (bIsShipping ? (bPublicLogs ? externalPackageDir : internalPackageDir) : externalPackageDir) +
				unrealGame + projectName + "/" + projectName + "/Saved/Logs/";

		commandfile = projectPackageDir + (bIsUE4 ? "UE4CommandLine.txt" : "UECommandLine.txt");
		logfile = logsPackageDir + projectName + ".log";

		replacements = new HashMap<String, String>();
		replacements.put("^ext/", externalPackageDir);
		replacements.put("^int/", internalPackageDir);
		replacements.put("^storage/", externalStorageDir);
		if (intcache != null)
		{
			replacements.put("^intcache/", intcache + "/");
		}
		if (extcache != null)
		{
			replacements.put("^extcache/", extcache + "/");
		}

		replacements.put("^packagename", packageName);
		replacements.put("^version", versionString);
		replacements.put("^obb", obbPackageDir);
		replacements.put("^mainobb", mainobb);
		replacements.put("^patchobb", patchobb);

		for (int overflowIndex=1; overflowIndex <= MAX_OVERFLOW_FILES; overflowIndex++)
		{
			String overflowobb = obbPackageDir + "overflow" + overflowIndex + "." + versionString + "." + packageName + ".obb";
			replacements.put("^overflow" + overflowIndex + "obb", overflowobb);
		}

		replacements.put("^engineversion", engineVersion);
		replacements.put("^projectname", projectName);
		replacements.put("^unreal/", unrealPackageDir);
		replacements.put("^project/", projectPackageDir);
		replacements.put("^engine/", enginePackageDir);
		replacements.put("^game/", gamePackageDir);
		replacements.put("^saved/", savedPackageDir);
		replacements.put("^logs/", logsPackageDir);

		replacements.put("^commandfile", commandfile);
		replacements.put("^logfile", logfile);
		replacements.put("^ip", ipAddress);

		// Advertise decompression capability for cmd 26 push. "Z" = GZIP (always available via
		// java.util.zip); "B" = Brotli, conditional on the org.brotli.dec artifact being on the
		// runtime classpath. Without this gate, a client connected to a Brotli-less build would
		// see "ZB" in ^compression, request Brotli, and get IOException at decompress time —
		// the client treats that as a push failure rather than falling back to GZIP.
		String CompressionCaps = IsBrotliAvailable() ? "ZB" : "Z";
		replacements.put("^compression", CompressionCaps);

		LastBaseDir = replacements.get("^ext/");

		// Create .nomedia files to prevent media scanner from indexing app data dirs.
		TryCreateNomedia(Paths.get(external).getParent());
		TryCreateNomedia(Paths.get(internal));
		TryCreateNomedia(Paths.get(obbdir));
	}

	private static void TryCreateNomedia(Path Dir)
	{
		try
		{
			Path NoMediaFile = Dir.resolve(".nomedia");
			if (!Files.exists(NoMediaFile))
			{
				Files.createDirectories(Dir);
				Files.createFile(NoMediaFile);
			}
		}
		catch (Exception E)
		{
			// Non-fatal: media scanner may still index, but app functions correctly.
		}
	}

	private byte[] GetTransferBuffer()
	{
		if (TransferBuffer == null)
		{
			TransferBuffer = new byte[FILE_BUFFERSIZE + 3];
		}
		LastBufferUseMs = 0;
		return TransferBuffer;
	}

	private byte[] GetDecompBuffer()
	{
		if (DecompBuffer == null)
		{
			DecompBuffer = new byte[FILE_BUFFERSIZE];
		}
		LastBufferUseMs = 0;
		return DecompBuffer;
	}

	private byte[] GetReadBuffer()
	{
		if (ReadBuffer == null)
		{
			ReadBuffer = new byte[READ_BUFFERSIZE];
		}
		LastBufferUseMs = 0;
		return ReadBuffer;
	}

	private void ReturnBuffers()
	{
		if (TransferBuffer != null || DecompBuffer != null || ReadBuffer != null)
		{
			LastBufferUseMs = System.currentTimeMillis();
		}
	}

	private void TryReleaseBuffersIfIdle()
	{
		if (LastBufferUseMs != 0 && System.currentTimeMillis() - LastBufferUseMs > BUFFER_IDLE_RELEASE_MS)
		{
			TransferBuffer = null;
			DecompBuffer = null;
			ReadBuffer = null;
			LastBufferUseMs = 0;
			Log.d(TAG, "Released transfer buffers after 5 min idle");
		}
	}

	String getIPAddress(boolean getIPv6)
	{
		try
		{
			List<NetworkInterface> interfaces = Collections.list(NetworkInterface.getNetworkInterfaces());
			for (NetworkInterface iface : interfaces)
			{
				List<InetAddress> addresses = Collections.list(iface.getInetAddresses());
				for (InetAddress address : addresses) {
					if (!address.isLoopbackAddress()) {
						String result = address.getHostAddress();

						// IP6 contains :'s
						boolean bIPv6 = result.indexOf(':') >= 0;
						if (bIPv6) {
							if (getIPv6) {
								// remove zone suffix if present
								int zoneIndex = result.indexOf('%');
								return zoneIndex < 0 ? result : result.substring(0, zoneIndex);
							}
						} else if (!getIPv6) {
							return result;
						}
					}
				}
			}
		}
		catch (Exception ex)
		{
		}
		return "";
	}

	private String getProp(String property)
	{
		// first try SystemProperties reflection
		try
		{
			java.lang.reflect.Method get = Class.forName("android.os.SystemProperties").getMethod("get", new Class[]{String.class});
			String propValue = (String)get.invoke(null, property);
			if (propValue != null)
			{
				return propValue;
			}
			return "";
		}
		catch (Exception e)
		{
		}

		// fall back to getprop command
		Process process = null;
		BufferedReader reader = null;
		String result = "";

		try
		{
			process = new ProcessBuilder().command("/system/bin/getprop", property).redirectErrorStream(true).start();
			reader = new BufferedReader(new InputStreamReader(process.getInputStream()));
			String line = reader.readLine();
			result = (line == null) ? "" : line;
		}
		catch (Exception e)
		{
			Log.d(TAG, "Unable to use getprop: " + e);
		}
		if (reader != null)
		{
			try
			{
				reader.close();
			}
			catch (IOException e)
			{
			}
		}
		if (process != null)
		{
			process.destroy();
		}
		return result;
	}

	void SendResponse(String results)
	{
//		Log.d(TAG, "Results: " + results);

		// make sure we send back UTF8
		byte[] rawBytes = results.getBytes(StandardCharsets.UTF_8);
		long size = rawBytes.length;
		long buffersize = size + 8;

		byte[] buffer = new byte[(int)buffersize];
		buffer[0] = (byte)(size & 255);
		buffer[1] = (byte)((size >> 8) & 255);
		buffer[2] = (byte)((size >> 16) & 255);
		buffer[3] = (byte)((size >> 24) & 255);
		buffer[4] = (byte)((size >> 32) & 255);
		buffer[5] = (byte)((size >> 40) & 255);
		buffer[6] = (byte)((size >> 48) & 255);
		buffer[7] = (byte)((size >> 56) & 255);

		System.arraycopy(rawBytes, 0, buffer, 8, (int)size);

		try {
			outputStream.write(buffer, 0, (int)buffersize);
			outputStream.flush();
		}
		catch (Exception e)
		{
			Log.d(TAG, "SendResponse failed: " + e.toString());
			ioException = true;
		}
	}

	// Allowlist check: returns true iff `resolvedPath` is inside one of the directory
	// substitutions registered in `replacements` (^ext/, ^int/, ^obb/, etc.).
	//
	// N1 note (intentionally not enforced everywhere): isAllowedPath is called by
	// CommandDirCreate / CommandDirDelete / CommandDirDeleteRecurse / CommandFileDelete /
	// CommandFileCopy / CommandFileMove / CommandSetMTime / CommandDirList / CommandDirListFlat —
	// i.e. mutating and listing ops. It is deliberately NOT called by FileRead / FileWrite /
	// FileWriteHandshake / FileWriteCompressed / FileWriteCompressedHandshake / FileReadCompressed /
	// QueryStorage. Rationale: the host needs to be able to read arbitrary paths the app UID
	// can reach (e.g. /proc/* for hardware probing, /sdcard/Download/* for content drops) and
	// the existing Unix permission model (app sandbox) already constrains what the server
	// process can touch. For privileged/system-signed apps this means an authenticated client
	// effectively gets the app UID's full filesystem reach on read/write paths — by design.
	// Tighten here only if the threat model changes (e.g. multi-tenant clients on the same port).
	boolean isAllowedPath(String resolvedPath)
	{
		String normalized = resolvedPath.endsWith("/") ? resolvedPath : resolvedPath + "/";
		for (Map.Entry<String, String> entry : replacements.entrySet())
		{
			String value = entry.getValue();
			if (value.endsWith("/") && normalized.startsWith(value))
			{
				return true;
			}
		}
		return false;
	}

	// Sentinel returned by FixupPath when path-traversal normalization escapes the allowed base
	// directory. Must NOT be a prefix of any value in `replacements`, so isAllowedPath() returns
	// false for it; must NOT be a real on-device path, so Files.* operations fail harmlessly.
	// "/dev/null/" is a kernel file (not a directory), so subdirectory operations under it always
	// fail with NotDirectoryException / ENOTDIR.
	static final String PATH_TRAVERSAL_REJECTED = "/dev/null/REJECTED_PATH_TRAVERSAL";

	String FixupPath(String path)
	{
		for (Map.Entry<String, String> entry : replacements.entrySet())
		{
			String key = entry.getKey();
			String value = entry.getValue();

			if (path.startsWith(key))
			{
				String resolved = value + path.substring(key.length());
				String normalized = Paths.get(resolved).normalize().toString();
				// Reject if normalization escapes the allowed base directory.
				if (!normalized.startsWith(value.endsWith("/") ? value : value + "/") && !normalized.equals(value.endsWith("/") ? value.substring(0, value.length() - 1) : value))
				{
					// SECURITY: previously returned `value` (the base directory itself) as a
					// "safe fallback". That was actively unsafe `value` IS in the allowlist, so
					// a subsequent CommandDirDeleteRecurse or CommandFileDelete on this fallback
					// would PASS isAllowedPath() and wipe the entire allowed subtree. The fix
					// returns a sentinel that is guaranteed NOT allowlisted (no allowlist entry
					// can be a prefix of "/dev/null/...") and not a real on-device path, so any
					// downstream Files.* call fails cleanly without touching real data.
					// Upgraded from Log.d to Log.w because this is a security-relevant rejection
					// that operators may want to alert on, not a routine debug event.
					Log.w(TAG, "FixupPath: path traversal rejected: " + path + " -> " + normalized);
					return PATH_TRAVERSAL_REJECTED;
				}
				return normalized;
			}
		}
		return path;
	}

	String FixupPathLastDir(String path, boolean bPreserve)
	{
		String oldLastBaseDir = LastBaseDir;

		if (path.startsWith("^^/"))
		{
			path = LastBaseDir + path.substring(3);
		}
		else if (path.startsWith("^-"))
		{
			int slashIndex = path.indexOf("/");
			if (slashIndex > 1)
			{
				int dropCount =  Integer.parseInt(path.substring(2, slashIndex)) + 1;
				int index;
				while ((dropCount-- > 0) && ((index = LastBaseDir.lastIndexOf("/")) >= 0))
				{
					LastBaseDir = LastBaseDir.substring(0, index);
				}
				path = LastBaseDir + path.substring(slashIndex);
			}
		}

		int lastSlashIndex = path.lastIndexOf("/");
		LastBaseDir = path.substring(0, lastSlashIndex + 1);

		if (bPreserve)
		{
			LastBaseDir = oldLastBaseDir;
		}

		return FixupPath(path);
	}

	public void CommandQuery(String params)
	{
		if (params.isEmpty())
		{
			ClearResponse();
			for (Map.Entry<String, String> entry : replacements.entrySet())
			{
				AppendResponse(entry.getKey() + "\t" + entry.getValue() + "\n");
			}
			AppendResponse("^^/\t" + LastBaseDir + "\n");
			SendResponse(response.toString());
			return;
		}
		String request = params;
		String result = FixupPathLastDir(request, true);
		if (result.equals(request))
		{
			request = request + "/";
			result = FixupPathLastDir(request, true);
		}

		SendResponse(result.equals(request) ? "Invalid" : result);
	}

	public void CommandDirExists(String params)
	{
		Path path = Paths.get(FixupPath(params));

		SendResponse(Files.isDirectory(path) ? "true" : "false");
	}

	public StringBuilder response = new StringBuilder();

	public void ClearResponse()
	{
		response = new StringBuilder();
	}

	public void AppendResponse(String data)
	{
		response.append(data);
	}

	public void CommandDirList(String params)
	{
		boolean recurse = false;
		boolean filesize = false;
		boolean attribs = false;
		boolean timestamp = false;
		ClearResponse();

		final int[] entryCount = {0};
		final int MAX_ENTRIES = 100000;

		int optionsIndex = params.indexOf(":");
		if (optionsIndex > 0)
		{
			String options = params.substring(0, optionsIndex);
			params = params.substring(optionsIndex+1);

			if (options.contains("R"))
			{
				recurse = true;
			}
			if (options.contains("S"))
			{
				filesize = true;
			}
			if (options.contains("A"))
			{
				attribs = true;
			}
			if (options.contains("T"))
			{
				timestamp = true;
			}
		}

		if (!params.endsWith("/"))
		{
			params += "/";
		}
		Path path = Paths.get(FixupPath(params));
		if (!isAllowedPath(path.toString()))
		{
			SendResponse("false access denied: " + path);
			return;
		}
		final String pathstring = path.toString();
		final int pathlen = path.toString().length() + 1;
		final boolean bRecursive = recurse;
		final boolean bFilesize = filesize;
		final boolean bAttributes = attribs;
		final boolean bTimestamp = timestamp;

		if (!Files.isDirectory(path))
		{
			SendResponse("");
			return;
		}

		try {
			Files.walkFileTree(path, new FileVisitor<Path>() {
				@Override
				public FileVisitResult preVisitDirectory(Path dir, BasicFileAttributes attrs) throws IOException {
					if (dir.toString().equals(pathstring))
					{
						return FileVisitResult.CONTINUE;
					}
					String attrib = "";
					String size = "";
					if (bAttributes)
					{
						try {
							Set<PosixFilePermission> permissions = Files.getPosixFilePermissions(dir);
							attrib = "d";
							attrib += (permissions.contains(PosixFilePermission.OWNER_READ)) ? "r" : "-";
							attrib += (permissions.contains(PosixFilePermission.OWNER_WRITE)) ? "w" : "-";
							attrib += (permissions.contains(PosixFilePermission.OWNER_EXECUTE)) ? "x" : "-";
							attrib += (permissions.contains(PosixFilePermission.GROUP_READ)) ? "r" : "-";
							attrib += (permissions.contains(PosixFilePermission.GROUP_WRITE)) ? "w" : "-";
							attrib += (permissions.contains(PosixFilePermission.GROUP_EXECUTE)) ? "x" : "-";
							attrib += (permissions.contains(PosixFilePermission.OTHERS_READ)) ? "r" : "-";
							attrib += (permissions.contains(PosixFilePermission.OTHERS_WRITE)) ? "w" : "-";
							attrib += (permissions.contains(PosixFilePermission.OTHERS_EXECUTE)) ? "x " : "- ";
						}
						catch (Exception e)
						{
						}
					}
					if (bFilesize) {
						try {
							size = Files.size(dir) + " ";
						} catch (Exception e) {
							size = "0 ";
						}
					}
					if (entryCount[0] >= MAX_ENTRIES)
					{
						return FileVisitResult.TERMINATE;
					}
					entryCount[0]++;
					String mtime = "";
					if (bTimestamp)
					{
						try
						{
							mtime = attrs.lastModifiedTime().toMillis() + " ";
						}
						catch (Exception e)
						{
							mtime = "0 ";
						}
					}
					AppendResponse("d " + attrib + size + mtime + dir.toString().substring(pathlen) + "\n");
					return bRecursive ? FileVisitResult.CONTINUE : FileVisitResult.SKIP_SUBTREE;
				}

				@Override
				public FileVisitResult visitFile(Path file, BasicFileAttributes attrs) throws IOException {
					String attrib = "";
					String size = "";
					if (bAttributes)
					{
						try {
							Set<PosixFilePermission> permissions = Files.getPosixFilePermissions(file);
							attrib = "-";
							attrib += (permissions.contains(PosixFilePermission.OWNER_READ)) ? "r" : "-";
							attrib += (permissions.contains(PosixFilePermission.OWNER_WRITE)) ? "w" : "-";
							attrib += (permissions.contains(PosixFilePermission.OWNER_EXECUTE)) ? "x" : "-";
							attrib += (permissions.contains(PosixFilePermission.GROUP_READ)) ? "r" : "-";
							attrib += (permissions.contains(PosixFilePermission.GROUP_WRITE)) ? "w" : "-";
							attrib += (permissions.contains(PosixFilePermission.GROUP_EXECUTE)) ? "x" : "-";
							attrib += (permissions.contains(PosixFilePermission.OTHERS_READ)) ? "r" : "-";
							attrib += (permissions.contains(PosixFilePermission.OTHERS_WRITE)) ? "w" : "-";
							attrib += (permissions.contains(PosixFilePermission.OTHERS_EXECUTE)) ? "x " : "- ";
						}
						catch (Exception e)
						{
						}
					}
					if (bFilesize) {
						try {
							size = Files.size(file) + " ";
						} catch (Exception e) {
							size = "0 ";
						}
					}

					if (entryCount[0] >= MAX_ENTRIES)
					{
						return FileVisitResult.TERMINATE;
					}
					entryCount[0]++;
					String mtime = "";
					if (bTimestamp)
					{
						try
						{
							mtime = attrs.lastModifiedTime().toMillis() + " ";
						}
						catch (Exception e)
						{
							mtime = "0 ";
						}
					}
					AppendResponse("f " + attrib + size + mtime + file.toString().substring(pathlen) + "\n");
					return FileVisitResult.CONTINUE;
				}

				@Override
				public FileVisitResult visitFileFailed(Path file, IOException exc) throws IOException {
					return FileVisitResult.CONTINUE;
				}

				@Override
				public FileVisitResult postVisitDirectory(Path dir, IOException exc) throws IOException {
					return FileVisitResult.CONTINUE;
				}
			});
		}
		catch (IOException e)
		{
			Log.d(TAG, "DirList failed: " + e.toString());
			SendSize(-1);
			return;
		}
		catch (Exception e)
		{
			Log.d(TAG, "DirList failed: " + e.toString());
			SendSize(-1);
			return;
		}
		SendResponse(response.toString());
	}

	private ArrayList<Path> directories;
	private void VisitDirectories(Path baseDir, int depth, boolean bTimestamp)
	{
		if (depth > 50)
		{
			Log.d(TAG, "VisitDirectories: depth limit reached at " + baseDir.toString());
			return;
		}
		AppendResponse(baseDir.toString() + ":\n");

		directories = new ArrayList<Path>();
		final String pathstring = baseDir.toString();
		try {
			Files.walkFileTree(baseDir, new FileVisitor<Path>() {
				@Override
				public FileVisitResult preVisitDirectory(Path dir, BasicFileAttributes attrs) throws IOException {
					if (dir.toString().equals(pathstring))
					{
						return FileVisitResult.CONTINUE;
					}
					directories.add(dir);
					return FileVisitResult.SKIP_SUBTREE;
				}

				@Override
				public FileVisitResult visitFile(Path file, BasicFileAttributes attrs) throws IOException {
					String Mtime = "";
					if (bTimestamp)
					{
						try
						{
							Mtime = attrs.lastModifiedTime().toMillis() + " ";
						}
						catch (Exception e)
						{
							Mtime = "0 ";
						}
					}
					AppendResponse(Mtime + file.getFileName() + "\n");
					return FileVisitResult.CONTINUE;
				}

				@Override
				public FileVisitResult visitFileFailed(Path file, IOException exc) throws IOException {
					return FileVisitResult.CONTINUE;
				}

				@Override
				public FileVisitResult postVisitDirectory(Path dir, IOException exc) throws IOException {
					return FileVisitResult.SKIP_SUBTREE;
				}
			});
		}
		catch (IOException e)
		{
			Log.d(TAG, "VisitDirectories IO error: " + e.toString());
		}
		catch (Exception e)
		{
			Log.d(TAG, "VisitDirectories error: " + e.toString());
		}

		for (Path dir : directories)
		{
			VisitDirectories(dir, depth + 1, bTimestamp);
		}
	}

	public void CommandDirListFlat(String params)
	{
		boolean recurse = true;
		boolean timestamp = false;
		ClearResponse();

		int optionsIndex = params.indexOf(":");
		if (optionsIndex > 0)
		{
			String options = params.substring(0, optionsIndex);
			params = params.substring(optionsIndex + 1);
			if (options.contains("T"))
			{
				timestamp = true;
			}
		}

		final boolean bTimestamp = timestamp;

		if (!params.endsWith("/"))
		{
			params += "/";
		}

		Path path = Paths.get(FixupPath(params));
		if (!isAllowedPath(path.toString()))
		{
			SendResponse("false access denied: " + path);
			return;
		}
		if (!Files.isDirectory(path))
		{
			SendResponse("");
			return;
		}
		VisitDirectories(path, 0, bTimestamp);
		SendResponse(response.toString());
	}

	private boolean DirCreateRecursive(String params)
	{
		try
		{
			File file = new File(params);
			return file.mkdirs();
		}
		catch (Exception e)
		{
		}
		return false;
	}

	/*  Note: file.mkdirs() is faster
	private boolean DirCreateRecursive(String params)
	{
		Path path = Paths.get(params);
		int lastIndex = path.getNameCount();

		// first walk find existing root
		int rootIndex = lastIndex;
		while (rootIndex > 0)
		{
			if (Files.isDirectory(path.subpath(0, rootIndex)))
			{
				break;
			}
			rootIndex--;
		}

		// create each directory until end
		while (rootIndex < lastIndex)
		{
			Path dirPath = path.subpath(0, ++rootIndex);
			try
			{
				Path dir = Files.createDirectory(dirPath);
			}
			catch (FileAlreadyExistsException e)
			{
				// this is ok
			}
			catch (NoSuchFileException e)
			{
				return false;
			}
			catch (IOException e)
			{
				return false;
			}
		}
		return true;
	}
	*/

	public void CommandDirCreateRecursive(String params)
	{
		if (!DirCreateRecursive(FixupPath(params))) {
			SendResponse("false\0mkdir failed: could not create directory tree");
			return;
		}
		SendResponse("true");
	}

	public void CommandDirCreate(String params)
	{
		Path path = Paths.get(FixupPath(params));
		if (!isAllowedPath(path.toString()))
		{
			SendResponse("false access denied: " + path);
			return;
		}

		try
		{
			Path dir = Files.createDirectory(path);
		}
		catch (FileAlreadyExistsException e)
		{
			// this is ok
		}
		catch (NoSuchFileException e)
		{
			// part of the path likely doesn't exist
			CommandDirCreateRecursive(params);
			return;
		}
		catch (IOException e)
		{
			Log.d(TAG, "DirCreate failed (" + e.getClass().getSimpleName() + "): " + e.getMessage());
			SendResponse("false\0mkdir failed: " + e.getMessage());
			return;
		}
		SendResponse("true");
	}

	public void CommandDirDelete(String params)
	{
		Path path = Paths.get(FixupPath(params));
		if (!isAllowedPath(path.toString()))
		{
			SendResponse("false\0access denied: " + path);
			return;
		}

		if (!Files.isDirectory(path))
		{
			SendResponse("false\0directory not found: " + path);
			return;
		}

		try
		{
			Files.delete(path);
		}
		catch (IOException e)
		{
			SendResponse("false\0rmdir failed: " + e.getMessage());
			return;
		}
		SendResponse("true");
	}

	public void CommandDirDeleteRecurse(String params)
	{
		Path path = Paths.get(FixupPath(params));
		if (!isAllowedPath(path.toString()))
		{
			SendResponse("false\0access denied: " + path);
			return;
		}

		if (!Files.isDirectory(path))
		{
			SendResponse("false\0directory not found: " + path);
			return;
		}

		try
		{
			Files.walkFileTree(path, new SimpleFileVisitor<Path>() {
				@Override
				public FileVisitResult visitFile(Path file, BasicFileAttributes attrs) throws IOException
				{
					Files.delete(file);
					return FileVisitResult.CONTINUE;
				}

				@Override
				public FileVisitResult postVisitDirectory(Path dir, IOException exc) throws IOException
				{
					Files.delete(dir);
					return FileVisitResult.CONTINUE;
				}
			});
		}
		catch (IOException e)
		{
			SendResponse("false\0rmdir -r failed: " + e.getMessage());
			return;
		}

		SendResponse("true");
	}

	public void CommandFileExists(String params)
	{
		Path path = Paths.get(FixupPath(params));

		SendResponse(Files.exists(path) ? "true" : "false");
	}

	public void CommandFileDelete(String params)
	{
		Path path = Paths.get(FixupPath(params));
//Log.d(TAG, "FileDelete: " + path.toString());

		if (!isAllowedPath(path.toString()))
		{
			Log.w(TAG, "FileDelete access denied: " + path.toString());
			SendResponse("false\0access denied: path outside allowed directories");
			return;
		}

		if (!Files.exists(path) || Files.isDirectory(path))
		{
			SendResponse("false\0file not found: " + path);
			return;
		}

		try
		{
			Files.delete(path);
		}
		catch (IOException e)
		{
			SendResponse("false\0delete failed: " + e.getMessage());
			return;
		}
		SendResponse("true");
	}

	public void CommandFileCopy(String source, String dest)
	{
		Path sourcePath = Paths.get(FixupPath(source));
		Path destPath = Paths.get(FixupPath(dest));

		if (!isAllowedPath(sourcePath.toString()) || !isAllowedPath(destPath.toString()))
		{
			Log.w(TAG, "FileCopy access denied: " + sourcePath + " -> " + destPath);
			SendResponse("false\0access denied: path outside allowed directories");
			return;
		}

		try
		{
			Files.copy(sourcePath, destPath, StandardCopyOption.REPLACE_EXISTING);
		}
		catch (FileAlreadyExistsException e)
		{
			Log.d(TAG, "FileCopy failed (FileAlreadyExists): " + e.getMessage());
			SendResponse("false\0copy failed (already exists): " + e.getMessage());
			return;
		}
		catch (IOException e)
		{
			Log.d(TAG, "FileCopy failed (" + e.getClass().getSimpleName() + "): " + e.getMessage());
			SendResponse("false\0copy failed: " + e.getMessage());
			return;
		}

		SendResponse("true");
	}

	public void CommandFileMove(String source, String dest)
	{
		Path sourcePath = Paths.get(FixupPath(source));
		Path destPath = Paths.get(FixupPath(dest));

		if (!isAllowedPath(sourcePath.toString()) || !isAllowedPath(destPath.toString()))
		{
			Log.w(TAG, "FileMove access denied: " + sourcePath + " -> " + destPath);
			SendResponse("false\0access denied: path outside allowed directories");
			return;
		}

		try
		{
			Files.move(sourcePath, destPath, StandardCopyOption.REPLACE_EXISTING);
		}
		catch (IOException e)
		{
			Log.d(TAG, "FileMove failed (" + e.getClass().getSimpleName() + "): " + e.getMessage());
			SendResponse("false\0move failed: " + e.getMessage());
			return;
		}

		SendResponse("true");
	}

	private void SendSize(long size)
	{
		byte[] buffer = new byte[8];
		buffer[0] = (byte) (size & 255);
		buffer[1] = (byte) ((size >> 8) & 255);
		buffer[2] = (byte) ((size >> 16) & 255);
		buffer[3] = (byte) ((size >> 24) & 255);
		buffer[4] = (byte) ((size >> 32) & 255);
		buffer[5] = (byte) ((size >> 40) & 255);
		buffer[6] = (byte) ((size >> 48) & 255);
		buffer[7] = (byte) ((size >> 56) & 255);

		try {
			outputStream.write(buffer, 0, 8);
			outputStream.flush();
		} catch (Exception e) {
			ioException = true;
		}
	}

	public void CommandFileRead(String params)
	{
		Path path = Paths.get(FixupPathLastDir(params, false));
//Log.d(TAG, "FileRead: " + path.toString());

		if (Files.isDirectory(path))
		{
			SendSize(-1);
			if (ClientVersion >= 102)
			{
				SendResponse("is a directory: " + path);
			}
			return;
		}
		if (!Files.exists(path))
		{
			SendSize(-1);
			if (ClientVersion >= 102)
			{
				SendResponse("file not found: " + path);
			}
			return;
		}

		try {
			long filesize = Files.size(path);

			// special case stream - cannot predetermine size
			if (filesize == 0 && path.toString().startsWith("/proc/"))
			{
				ClearResponse();
				try (BufferedReader reader = new BufferedReader(new FileReader(new File(path.toString()))))
				{
					String line;
					while ((line = reader.readLine()) != null)
					{
						AppendResponse(line + "\n");
					}
				}
				catch (IOException ie)
				{
					SendSize(-1);
					if (ClientVersion >= 102)
					{
						SendResponse("read failed: " + ie.getMessage());
					}
					return;
				}
				byte[] ProcBytes = response.toString().getBytes(java.nio.charset.StandardCharsets.UTF_8);
				if (ClientVersion >= 104)
				{
					SendSize(ProcBytes.length);
					SendSize(0L);                 // mtime sentinel: /proc files have no useful mtime
					try
					{
						outputStream.write(ProcBytes);
						outputStream.flush();
					}
					catch (IOException ie)
					{
						ioException = true;
					}
				}
				else
				{
					SendResponse(response.toString());
				}
				return;
			}

			// H1 fix: open the input stream BEFORE sending the size/mtime header. If the open
			// throws (race with delete, permission flip, ENFILE), we can send size=-1 + an error
			// string and keep the connection in sync instead of leaving the client hanging on
			// bytes that will never arrive.
			InputStream reader;
			try
			{
				reader = Files.newInputStream(path);
			}
			catch (IOException openEx)
			{
				SendSize(-1);
				if (ClientVersion >= 102)
				{
					SendResponse("read failed: " + openEx.getMessage());
				}
				return;
			}

			// H2 fix: try-with-resources guarantees the stream is closed on every exit path
			// (write failure, EOF, exception); the previous explicit reader.close() at the end
			// was skipped if outputStream.write threw mid-loop.
			try (InputStream r = reader)
			{
				SendSize(filesize);
				if (ClientVersion >= 104)
				{
					long MTimeMs = 0L;
					try
					{
						MTimeMs = Files.getLastModifiedTime(path).toMillis();
					}
					catch (IOException ie)
					{
						// leave MTimeMs == 0 (sentinel: unknown)
					}
					SendSize(MTimeMs);
				}

				byte[] buffer = GetReadBuffer();
				while (filesize > 0)
				{
					int chunk = filesize < READ_BUFFERSIZE ? (int)filesize : READ_BUFFERSIZE;
					int readBytes = r.read(buffer, 0, chunk);
					if (readBytes == -1)
					{
						Log.d(TAG, "FileRead: unexpected EOF with " + filesize + " bytes remaining in " + path.toString());
						break;
					}
					if (readBytes > 0)
					{
						outputStream.write(buffer, 0, readBytes);
						filesize -= readBytes;
					}
				}
				outputStream.flush();
			}
		}
		catch (IOException e)
		{
			Log.d(TAG, "FileRead IO error on " + path.toString() + ": " + e.toString());
		}
	}

	private void IgnoreData(long size)
	{
		try
		{
			long remaining = size;
			while (remaining > 0)
			{
				long skipped = inputStream.skip(remaining);
				if (skipped <= 0)
				{
					break;
				}
				remaining -= skipped;
			}
			dataRemaining -= size;
		}
		catch (Exception e)
		{
			ioException = true;
		}
	}

	public void CommandFileWrite(String params)
	{
		Path path = Paths.get(FixupPathLastDir(params, false));
//Log.d(TAG, "FileWrite: " + path.toString());

		long filesize = dataRemaining;

		while (true)
		{
			try (FileChannel writer = FileChannel.open(path, StandardOpenOption.WRITE, StandardOpenOption.CREATE, StandardOpenOption.TRUNCATE_EXISTING))
			{
				byte[] buffer = GetTransferBuffer();

				while (filesize > 0)
				{
					int chunk = filesize < FILE_BUFFERSIZE ? (int)filesize : FILE_BUFFERSIZE;
					int readBytes = inputStream.read(buffer, 0, chunk);
					if (readBytes == -1)
					{
						writer.close();
						Log.d(TAG, "FileWrite premature EOF for " + path.toString());
						SendSize(-1);
						if (ClientVersion >= 102)
						{
							SendResponse("write failed: premature EOF");
						}
						ioException = true;
						return;
					}
					if (readBytes > 0)
					{
						writer.write(ByteBuffer.wrap(buffer, 0, readBytes));
						filesize -= readBytes;
						dataRemaining -= readBytes;
					}
				}
				break;
			}
			catch (NoSuchFileException fe)
			{
				int lastIndex = path.getNameCount();
				if (!DirCreateRecursive(path.subpath(0, lastIndex - 1).toString()))
				{
					Log.d(TAG, "FileWrite failed: could not create parent directory for " + path.toString());
					SendSize(-1);
					if (ClientVersion >= 102)
					{
						SendResponse("write failed: could not create parent directory");
					}
					IgnoreData(dataRemaining);
					return;
				}
			}
			catch (Exception e)
			{
				Log.d(TAG, "FileWrite failed: " + path.toString() + ": " + e.toString());
				SendSize(-1);
				if (ClientVersion >= 102)
				{
					SendResponse("write failed: " + e.getMessage());
				}
				IgnoreData(dataRemaining);
				return;
			}
		}

		SendSize(0);
	}

	// Receives file data and discards it without writing — used for pure transfer speed tests.
	public void CommandFileWriteNull(String params)
	{
		byte[] Buffer = GetTransferBuffer();
		long Remaining = dataRemaining;
		try
		{
			while (Remaining > 0)
			{
				int Chunk = (int)Math.min(Remaining, FILE_BUFFERSIZE);
				int ReadBytes = inputStream.read(Buffer, 0, Chunk);
				if (ReadBytes == -1)
				{
					SendSize(-1);
					if (ClientVersion >= 102)
					{
						SendResponse("null write failed: premature EOF");
					}
					ioException = true;
					return;
				}
				if (ReadBytes > 0)
				{
					Remaining -= ReadBytes;
					dataRemaining -= ReadBytes;
				}
			}
		}
		catch (Exception e)
		{
			SendSize(-1);
			if (ClientVersion >= 102)
			{
				SendResponse("null write failed: " + e.getMessage());
			}
			return;
		}
		SendSize(0);
	}

	private void CommandQueryStorage(String params)
	{
		String ResolvedPath = FixupPathLastDir(params, true);
		try
		{
			java.io.File Dir = new java.io.File(ResolvedPath);
			while (Dir != null && !Dir.exists())
			{
				Dir = Dir.getParentFile();
			}
			if (Dir == null)
			{
				SendSize(-1);
				return;
			}
			android.os.StatFs Stats = new android.os.StatFs(Dir.getAbsolutePath());
			SendSize(Stats.getAvailableBytes());
			SendSize(Stats.getTotalBytes());
		}
		catch (Exception e)
		{
			Log.d(TAG, "QueryStorage failed: " + e.toString());
			SendSize(-1);
		}
	}

	// v104+. Sets the last-modified time on a file. Used for future push-side mtime preserve;
	// not invoked by current host code.
	// Wire: dispatcher reads 8 bytes of mtime_ms then calls handler with (timestampBytes, params).
	public void CommandSetMTime(byte[] mtimeBytes, String params)
	{
		Path path = Paths.get(FixupPathLastDir(params, false));

		if (!isAllowedPath(path.toString()))
		{
			SendSize(-1);
			if (ClientVersion >= 102)
			{
				SendResponse("setmtime: access denied");
			}
			return;
		}

		// Decode int64 LE
		long MTimeMs = ByteBuffer.wrap(mtimeBytes).order(ByteOrder.LITTLE_ENDIAN).getLong();

		if (MTimeMs <= 0L)
		{
			SendSize(-1);
			if (ClientVersion >= 102)
			{
				SendResponse("setmtime: invalid mtime");
			}
			return;
		}

		if (!Files.exists(path))
		{
			SendSize(-1);
			if (ClientVersion >= 102)
			{
				SendResponse("setmtime: file not found");
			}
			return;
		}

		try
		{
			Files.setLastModifiedTime(path, java.nio.file.attribute.FileTime.fromMillis(MTimeMs));
			SendSize(0);
		}
		catch (Exception e)
		{
			SendSize(-1);
			if (ClientVersion >= 102)
			{
				SendResponse("setmtime: " + e.getMessage());
			}
		}
	}

	public void CommandFileWriteHandshake(byte[] timestamp, String params)
	{
		String fixedFilename = FixupPathLastDir(params, false);
		Path path = Paths.get(fixedFilename);
//Log.d(TAG, "FileWriteHandshake: " + path.toString());
		long filesize = dataRemaining;

		if (Files.isDirectory(path))
		{
			Log.d(TAG, "FileWriteHandshake failed: " + path.toString());
			SendSize(-1);
			return;
		}

		// make sure the directory exists if file doesn't
		int lastIndex = path.getNameCount();
		Path basedir = path.subpath(0, lastIndex - 1);
		if (!Files.isDirectory(basedir))
		{
			if (!DirCreateRecursive(basedir.toString()))
			{
				SendSize(-1);
				return;
			}
		}

		byte[] buffer = GetTransferBuffer();

		// check for inprogress file to resume
		Path inprogressDataPath = Paths.get(fixedFilename+"_inprogress_.data");
		Path inprogressTimePath = Paths.get(fixedFilename+"_inprogress_.time");
		long currentSize = 0;
		try (InputStream reader = Files.newInputStream(inprogressTimePath))
		{
			currentSize = Files.size(inprogressDataPath);

			// validate timestamp to confirm attempting to resume same file
			int readBytes = reader.read(buffer, 0, 8);

			if (readBytes != 8 || buffer[0] != timestamp[0] || buffer[1] != timestamp[1] || buffer[2] != timestamp[2] || buffer[3] != timestamp[3] ||
				buffer[4] != timestamp[4] || buffer[5] != timestamp[5] || buffer[6] != timestamp[6] || buffer[7] != timestamp[7])
			{
				currentSize = 0;
			}
		}
		catch (Exception e)
		{
			currentSize = 0;
		}

		// write timestamp file if new
		if (currentSize == 0)
		{
			try (OutputStream writer = Files.newOutputStream(inprogressTimePath))
			{
				writer.write(timestamp, 0, 8);
			}
			catch (Exception e)
			{
				Log.d(TAG, "FileWriteHandshake failed: " + path.toString(), e);
				SendSize(-1);
				return;
			}
		}

		// request data from currentSize (0 for full file)
		dataRemaining = filesize - currentSize;
		SendSize(currentSize);

		FileChannel writer = null;
		boolean Success = false;
		try
		{
			if (currentSize == 0)
			{
				writer = FileChannel.open(inprogressDataPath, StandardOpenOption.WRITE, StandardOpenOption.CREATE, StandardOpenOption.TRUNCATE_EXISTING);
			}
			else
			{
				writer = FileChannel.open(inprogressDataPath, StandardOpenOption.WRITE, StandardOpenOption.APPEND);
			}

			while (dataRemaining > 0)
			{
				int chunk = dataRemaining < FILE_BUFFERSIZE ? (int)dataRemaining : FILE_BUFFERSIZE;
				int readBytes = inputStream.read(buffer, 0, chunk);
				if (readBytes == -1)
				{
					ioException = true;
					SendResponse("false");
					return;
				}
				if (readBytes > 0)
				{
					writer.write(ByteBuffer.wrap(buffer, 0, readBytes));
					dataRemaining -= readBytes;
				}
			}
			Success = true;
		}
		catch (Exception e)
		{
			IgnoreData(dataRemaining);
			Log.d(TAG, "FileWriteHandshake failed: " + path.toString(), e);
			SendResponse("false");
			return;
		}
		finally
		{
			// always close writer and clean up inprogress files on any failure path
			try
			{
				if (writer != null)
				{
					writer.close();
				}
				if (!Success)
				{
					Files.delete(inprogressTimePath);
					Files.delete(inprogressDataPath);
				}
			}
			catch (Exception e2)
			{
			}
		}

		// finalize file (delete timestamp and move in progress data to correct filename)
		try
		{
			Files.delete(inprogressTimePath);
			Files.move(inprogressDataPath, path, StandardCopyOption.REPLACE_EXISTING);
		}
		catch (Exception e)
		{
			SendResponse("false");
			return;
		}
		SendResponse("true");
	}

	public void CommandFileWriteCompressedOodle(String params)
	{
		Path path = Paths.get(FixupPathLastDir(params.substring(1), false));
//Log.d(TAG, "FileWriteCompressed: " + path.toString());

		long filesize = dataRemaining;
		boolean bUSB = TAG == "UEFS";
		dataRemaining = 0;

		byte[] buffer = GetTransferBuffer();

		int handle = nativeCreateFile(path.toString(), FILE_BUFFERSIZE, bUSB);
		if (handle == -1)
		{
			return;
		}

		byte[] header = new byte[3];

		try {
			while (filesize > 0) {
				int readBytes;
				int headerOffset = 0;
				int headerBytes = 3;
				while (headerBytes > 0) {
					readBytes = inputStream.read(header, headerOffset, headerBytes);
					if (readBytes == -1) {
						nativeCloseFile(handle, bUSB);
						ioException = true;
						return;
					}
					headerOffset += readBytes;
					headerBytes -= readBytes;
				}

				// zero indicates uncompressed 1M chunk
				int chunk = ((int) header[0] & 0xff) + (((int) header[1] & 0xff) << 8) + (((int) header[2] & 0xff) << 16);
				boolean bUncompressed = (chunk == 0);
				chunk = (bUncompressed ? 1048576 : chunk);
				// Defense-in-depth: Oodle compressed chunk is followed by a 3-byte raw-size header,
				// so the on-wire payload is chunk + 3. A larger value indicates protocol desync;
				// fail fast instead of throwing an opaque IndexOutOfBoundsException.
				if (chunk + 3 > buffer.length) {
					Log.d(TAG, "FileWriteCompressedOodle: chunk size " + chunk + " exceeds buffer " + buffer.length + " — protocol desync");
					nativeCloseFile(handle, bUSB);
					ioException = true;
					return;
				}
				int offset = 0;
				int remaining = chunk;
				if (bUncompressed) {
					while (remaining > 0) {
						readBytes = inputStream.read(buffer, offset, remaining);
						if (readBytes == -1) {
							nativeCloseFile(handle, bUSB);
							ioException = true;
							return;
						}
						filesize -= readBytes;
						offset += readBytes;
						remaining -= readBytes;
					}
					nativeWrite(handle, buffer, offset);
					continue;
				}

				remaining += 3;
				while (remaining > 0) {
					readBytes = inputStream.read(buffer, offset, remaining);
					if (readBytes == -1) {
						nativeCloseFile(handle, bUSB);
						ioException = true;
						return;
					}
					offset += readBytes;
					remaining -= readBytes;
				}

				// use Ooodle decompression
				int rawBytes = ((int) buffer[0] & 0xff) + (((int) buffer[1] & 0xff) << 8) + (((int) buffer[2] & 0xff) << 16);
				readBytes = nativeOodleDecompress(buffer, chunk, handle, rawBytes, bUSB);
				filesize -= readBytes;
			}
			nativeCloseFile(handle, bUSB);
		}
		catch (Exception e)
		{
			Log.d(TAG, "FileWriteCompressedOodle failed: " + e.toString());
			// Desync guard: dataRemaining was set to 0 at entry (chunked protocol), so the
			// IgnoreData call below would drain zero bytes. If the exception fired mid-chunk
			// (native write/decompress, or any inputStream.read past the explicit -1 guards),
			// there are unread chunk bytes on the wire that the next command read would
			// misinterpret. Close the connection to keep the dispatcher in sync.
			ioException = true;
			//SendResponse("false");
			return;
		}

		//SendResponse("true");
	}

	public void CommandFileWriteCompressed(String params)
	{
		char CompressType = params.charAt(0);
		if (CompressType == 'O')
		{
			CommandFileWriteCompressedOodle(params);
			return;
		}

		Path path = Paths.get(FixupPathLastDir(params.substring(1), false));
//Log.d(TAG, "FileWriteCompressed: " + path.toString());

		long filesize = dataRemaining;
		dataRemaining = 0;

		byte[] buffer = GetTransferBuffer();
		byte[] decompbuffer = GetDecompBuffer();
		byte[] decompBuf2 = new byte[FILE_BUFFERSIZE];

		while (true)
		{
			try
			{
				byte[] header = new byte[3];

				AsynchronousFileChannel writer = AsynchronousFileChannel.open(path, StandardOpenOption.WRITE, StandardOpenOption.CREATE, StandardOpenOption.TRUNCATE_EXISTING);
				Future<Integer> writeFuture = null;
				byte[] curDecomp = decompbuffer;
				long fileOffset = 0;
				while (filesize > 0)
				{
					// Wait for previous async write before reusing the decomp buffer
					if (writeFuture != null)
					{
						writeFuture.get();
						writeFuture = null;
					}
					int readBytes;
					int headerOffset = 0;
					int headerBytes = 3;
					while (headerBytes > 0)
					{
						readBytes = inputStream.read(header, headerOffset, headerBytes);
						if (readBytes == -1)
						{
							writer.close();
							ioException = true;
							return;
						}
						headerOffset += readBytes;
						headerBytes -= readBytes;
					}

					// zero indicates uncompressed 1M chunk
					int chunk = ((int)header[0] & 0xff) + (((int)header[1] & 0xff) << 8) + (((int)header[2] & 0xff) << 16);
					boolean bUncompressed = (chunk == 0);
					chunk = (bUncompressed ? 1048576 : chunk);
					// Defense-in-depth: a chunk size larger than the receive buffer means the
					// client/server have desynced (e.g. oversize ArrayPool buffer leaking padding
					// bytes onto the wire). Fail fast with a categorized error instead of letting
					// BufferedInputStream throw an opaque IndexOutOfBoundsException.
					if (chunk > buffer.length)
					{
						Log.d(TAG, "FileWriteCompressed: chunk size " + chunk + " exceeds buffer " + buffer.length + " — protocol desync");
						writer.close();
						ioException = true;
						return;
					}
					int offset = 0;
					int remaining = chunk;
					if (bUncompressed)
					{
						while (remaining > 0)
						{
							readBytes = inputStream.read(buffer, offset, remaining);
							if (readBytes == -1)
							{
								writer.close();
								ioException = true;
								return;
							}
							filesize -= readBytes;
							offset += readBytes;
							remaining -= readBytes;
						}
						writer.write(ByteBuffer.wrap(buffer, 0, offset), fileOffset).get();
						fileOffset += offset;
						continue;
					}

					// decompress chunk -- 'Z' = GZIP, 'B' = Brotli (API 31+)
					if (CompressType == 'Z' || CompressType == 'B')
					{
						while (remaining > 0)
						{
							readBytes = inputStream.read(buffer, offset, remaining);
							if (readBytes == -1)
							{
								writer.close();
								ioException = true;
								return;
							}
							offset += readBytes;
							remaining -= readBytes;
						}

						ByteArrayInputStream byteArrayStream = new ByteArrayInputStream(buffer, 0, chunk);
						try
						{
							InputStream decompStream = (CompressType == 'B')
								? CreateBrotliInputStream(byteArrayStream)
								: new GZIPInputStream(byteArrayStream);
							int totalDecomp = 0;
							while (totalDecomp < curDecomp.length)
							{
								readBytes = decompStream.read(curDecomp, totalDecomp, curDecomp.length - totalDecomp);
								if (readBytes == -1)
								{
									break;
								}
								totalDecomp += readBytes;
							}
							decompStream.close();
							filesize -= totalDecomp;
							writeFuture = writer.write(ByteBuffer.wrap(curDecomp, 0, totalDecomp), fileOffset);
							fileOffset += totalDecomp;
							curDecomp = (curDecomp == decompbuffer) ? decompBuf2 : decompbuffer;
						}
						catch (IOException e)
						{
							Log.d(TAG, "Decompression failed (" + CompressType + "): " + e.toString());
							writer.close();
							ioException = true;
							return;
						}
					}
					else
					{
						// unknown compression type !
						writer.close();
						ioException = true;
						return;
					}
				}
				if (writeFuture != null)
				{
					writeFuture.get();
				}
				writer.close();
				break;
			}
			catch (NoSuchFileException fe)
			{
				int lastIndex = path.getNameCount();
				if (!DirCreateRecursive(path.subpath(0, lastIndex - 1).toString()))
				{
				// Can't drain — chunks not yet read; close connection to avoid desync
					ioException = true;
					return;
				}
			}
			catch (Exception e)
			{
				Log.d(TAG, "FileWriteCompressed failed: " + e.toString());
				// Send the error detail first so the client can read it (and detect ENOSPC) before
				// the socket closes.
				SendResponse("write failed: " + e.getMessage());
				// Desync guard: CommandFileWriteCompressed sets dataRemaining=0 at entry because
				// the chunked protocol manages its own byte counter. If the exception occurred
				// mid-chunk (e.g. writer.write or writeFuture.get throwing on ENOSPC, or a runtime
				// exception during decompress), there are unread chunk bytes still on the wire that
				// the next command read would misinterpret as a command header. We can't safely
				// drain — we don't know how many chunks the client already pushed — so close the
				// connection. The previous code's "All chunks already read" comment was only true
				// when the exception fired on the FINAL writer.close() / future.get(), which is
				// not the only path that reaches here.
				ioException = true;
				return;
			}
		}

		SendResponse("true");
	}

	// v105+ — compressed write with resume. Mirrors CommandFileWriteHandshake's
	// inprogress-data/inprogress-time sidecar pattern. Oodle is intentionally NOT supported here;
	// the host gates Oodle to cmd 26 only because the native Oodle path uses different file-handle
	// semantics that don't compose cleanly with resume. GZIP ('Z') and Brotli ('B') only.
	//
	// Wire shape (request):  [cmd=32][paramSize:i48][timestamp:i64][compType:char][path:utf8][\0][chunks...]
	// Wire shape (reply):    [size:i64]  where size = resume offset in DECOMPRESSED bytes
	//                                          -1 = error; 0 = full transfer; N = client should resume at N
	// After replying, the server reads chunks until decompressed-bytes-received == (declared filesize - resume offset).
	public void CommandFileWriteCompressedHandshake(byte[] timestamp, String params)
	{
		char CompressType = params.charAt(0);
		if (CompressType != 'Z' && CompressType != 'B')
		{
			// Oodle/unknown: not supported on resume path
			SendSize(-1);
			if (ClientVersion >= 102)
			{
				SendResponse("filewritecompressedhandshake: only GZIP/Brotli supported on this command");
			}
			IgnoreData(dataRemaining);
			return;
		}

		String fixedFilename = FixupPathLastDir(params.substring(1), false);
		Path path = Paths.get(fixedFilename);
		long filesize = dataRemaining;

		if (Files.isDirectory(path))
		{
			Log.d(TAG, "FileWriteCompressedHandshake failed (is a directory): " + path.toString());
			SendSize(-1);
			if (ClientVersion >= 102)
			{
				SendResponse("filewritecompressedhandshake: target is a directory");
			}
			IgnoreData(dataRemaining);
			return;
		}

		// Make sure the directory exists
		int lastIndex = path.getNameCount();
		Path basedir = path.subpath(0, lastIndex - 1);
		if (!Files.isDirectory(basedir))
		{
			if (!DirCreateRecursive(basedir.toString()))
			{
				SendSize(-1);
				if (ClientVersion >= 102)
				{
					SendResponse("filewritecompressedhandshake: could not create parent directory");
				}
				IgnoreData(dataRemaining);
				return;
			}
		}

		byte[] tsBuf = new byte[8];

		// Check for inprogress file to resume
		Path inprogressDataPath = Paths.get(fixedFilename + "_inprogress_.data");
		Path inprogressTimePath = Paths.get(fixedFilename + "_inprogress_.time");
		long currentSize = 0;
		try (InputStream reader = Files.newInputStream(inprogressTimePath))
		{
			currentSize = Files.size(inprogressDataPath);
			int readBytes = reader.read(tsBuf, 0, 8);
			if (readBytes != 8
				|| tsBuf[0] != timestamp[0] || tsBuf[1] != timestamp[1]
				|| tsBuf[2] != timestamp[2] || tsBuf[3] != timestamp[3]
				|| tsBuf[4] != timestamp[4] || tsBuf[5] != timestamp[5]
				|| tsBuf[6] != timestamp[6] || tsBuf[7] != timestamp[7])
			{
				currentSize = 0;
			}
		}
		catch (Exception e)
		{
			currentSize = 0;
		}

		// Write timestamp file if starting fresh
		if (currentSize == 0)
		{
			try (OutputStream writer = Files.newOutputStream(inprogressTimePath))
			{
				writer.write(timestamp, 0, 8);
			}
			catch (Exception e)
			{
				Log.d(TAG, "FileWriteCompressedHandshake: timestamp write failed: " + path.toString(), e);
				SendSize(-1);
				if (ClientVersion >= 102)
				{
					SendResponse("filewritecompressedhandshake: could not write timestamp sidecar");
				}
				IgnoreData(dataRemaining);
				return;
			}
		}

		// Tell client where to resume (0 = full, currentSize = append)
		SendSize(currentSize);

		// We expect (filesize - currentSize) DECOMPRESSED bytes worth of chunked compressed data
		long remaining = filesize - currentSize;
		dataRemaining = 0;       // chunked protocol manages its own byte counter

		byte[] buffer = GetTransferBuffer();
		byte[] decompbuffer = GetDecompBuffer();
		byte[] decompBuf2 = new byte[FILE_BUFFERSIZE];

		FileChannel writer = null;
		boolean Success = false;
		try
		{
			if (currentSize == 0)
			{
				writer = FileChannel.open(inprogressDataPath, StandardOpenOption.WRITE, StandardOpenOption.CREATE, StandardOpenOption.TRUNCATE_EXISTING);
			}
			else
			{
				writer = FileChannel.open(inprogressDataPath, StandardOpenOption.WRITE, StandardOpenOption.APPEND);
			}

			byte[] header = new byte[3];
			byte[] curDecomp = decompbuffer;

			while (remaining > 0)
			{
				// Read chunk header
				int readBytes;
				int headerOffset = 0;
				int headerBytes = 3;
				while (headerBytes > 0)
				{
					readBytes = inputStream.read(header, headerOffset, headerBytes);
					if (readBytes == -1)
					{
						ioException = true;
						SendResponse("filewritecompressedhandshake: short read on chunk header");
						return;
					}
					headerOffset += readBytes;
					headerBytes -= readBytes;
				}

				int chunkBytes = ((int)header[0] & 0xff) + (((int)header[1] & 0xff) << 8) + (((int)header[2] & 0xff) << 16);
				boolean bUncompressed = (chunkBytes == 0);
				int payloadSize = bUncompressed ? FILE_BUFFERSIZE : chunkBytes;
				int offset = 0;
				int leftInChunk = payloadSize;

				if (bUncompressed)
				{
					// Raw 1 MB chunk — read directly into buffer, write directly to disk
					while (leftInChunk > 0)
					{
						readBytes = inputStream.read(buffer, offset, leftInChunk);
						if (readBytes == -1)
						{
							ioException = true;
							SendResponse("filewritecompressedhandshake: short read on raw chunk body");
							return;
						}
						offset += readBytes;
						leftInChunk -= readBytes;
					}
					writer.write(ByteBuffer.wrap(buffer, 0, offset));
					remaining -= offset;
					continue;
				}

				// Compressed chunk: read into `buffer`, decompress into `curDecomp`
				while (leftInChunk > 0)
				{
					readBytes = inputStream.read(buffer, offset, leftInChunk);
					if (readBytes == -1)
					{
						ioException = true;
						SendResponse("filewritecompressedhandshake: short read on compressed chunk body");
						return;
					}
					offset += readBytes;
					leftInChunk -= readBytes;
				}

				// Match CommandFileWriteCompressed: 'Z' = GZIP, 'B' = Brotli (filtered at entry).
				ByteArrayInputStream byteArrayStream = new ByteArrayInputStream(buffer, 0, chunkBytes);
				InputStream decompStream = (CompressType == 'B')
					? CreateBrotliInputStream(byteArrayStream)
					: new GZIPInputStream(byteArrayStream);
				int decompressedBytes = 0;
				int n;
				while (decompressedBytes < curDecomp.length)
				{
					n = decompStream.read(curDecomp, decompressedBytes, curDecomp.length - decompressedBytes);
					if (n == -1)
					{
						break;
					}
					decompressedBytes += n;
				}
				decompStream.close();

				writer.write(ByteBuffer.wrap(curDecomp, 0, decompressedBytes));
				remaining -= decompressedBytes;
			}

			Success = true;
		}
		catch (Exception e)
		{
			Log.d(TAG, "FileWriteCompressedHandshake failed: " + path.toString(), e);
			SendResponse("filewritecompressedhandshake: " + e.getMessage());
			// Desync guard: same hazard as CommandFileWriteCompressed — dataRemaining=0 at entry,
			// chunked protocol manages its own counter, mid-chunk exception leaves unread bytes on
			// the wire. The finally below intentionally preserves the inprogress sidecar files so
			// the next connection's retry can resume; the current connection itself must close.
			ioException = true;
			return;
		}
		finally
		{
			try
			{
				if (writer != null)
				{
					writer.close();
				}
				// On failure, leave the inprogress files in place so the client can retry & resume.
				// Only clean up after Success branch's rename below; if Success is false we keep them.
			}
			catch (Exception e2)
			{
			}
		}

		// Finalize: delete timestamp sidecar, rename inprogress data over final path
		try
		{
			Files.delete(inprogressTimePath);
			Files.move(inprogressDataPath, path, StandardCopyOption.REPLACE_EXISTING);
		}
		catch (Exception e)
		{
			SendResponse("filewritecompressedhandshake: finalize failed: " + e.getMessage());
			return;
		}
		SendResponse("true");
	}

	// Reflection-loaded BrotliInputStream constructor cache. Resolved on first use; null after
	// resolution means "not available in this build environment" (no org.brotli.dec artifact).
	// Resolution status (-1 unattempted, 0 available, 1 unavailable) is stored separately because
	// a null `BrotliInputStreamCtor` is also the "unavailable" sentinel and we don't want to
	// re-attempt Class.forName on every chunk.
	private static volatile Constructor<?> BrotliInputStreamCtor = null;
	private static volatile int BrotliResolutionState = -1;

	private static boolean IsBrotliAvailable()
	{
		if (BrotliResolutionState != -1)
		{
			return BrotliResolutionState == 0;
		}
		try
		{
			Class<?> Cls = Class.forName("org.brotli.dec.BrotliInputStream");
			BrotliInputStreamCtor = Cls.getConstructor(InputStream.class);
			BrotliResolutionState = 0;
			return true;
		}
		catch (ClassNotFoundException | NoSuchMethodException e)
		{
			BrotliResolutionState = 1;
			return false;
		}
	}

	private InputStream CreateBrotliInputStream(InputStream Source) throws IOException
	{
		if (!IsBrotliAvailable())
		{
			throw new IOException("Brotli decompression not available in this build (org.brotli.dec.BrotliInputStream not on classpath)");
		}
		try
		{
			return (InputStream)BrotliInputStreamCtor.newInstance(Source);
		}
		catch (Exception e)
		{
			throw new IOException("Failed to create BrotliInputStream: " + e.getMessage(), e);
		}
	}

	private Object[] CompressChunk(byte[] ReadBuf, int TotalRead, char CompType)
	{
		ByteArrayOutputStream CompStream = new ByteArrayOutputStream(TotalRead);
		try
		{
			// Brotli encode deferred (no encoder library yet); always use GZIP
			//if (CompType == 'B')
			//{
			//	BrotliOutputStream BrotliOut = new BrotliOutputStream(CompStream);
			//	BrotliOut.write(ReadBuf, 0, TotalRead);
			//	BrotliOut.close();
			//}
			//else
			{
				GZIPOutputStream GzipOut = new GZIPOutputStream(CompStream);
				GzipOut.write(ReadBuf, 0, TotalRead);
				GzipOut.close();
			}
		}
		catch (IOException e) {}
		byte[] Compressed = CompStream.toByteArray();
		boolean bRaw = (TotalRead == FILE_BUFFERSIZE && Compressed.length >= TotalRead);
		return new Object[]{Compressed, Compressed.length, bRaw, TotalRead, ReadBuf};
	}

	public void CommandFileReadCompressed(String Params)
	{
		char RequestedType = Params.charAt(0);
		Path FilePath = Paths.get(FixupPathLastDir(Params.substring(1), false));

		char ActualType = 'Z'; // Brotli encode deferred; always send GZIP regardless of request

		try
		{
			outputStream.write((byte)ActualType);
		}
		catch (IOException e)
		{
			ioException = true;
			return;
		}

		if (!Files.exists(FilePath) || Files.isDirectory(FilePath))
		{
			SendSize(-1);
			return;
		}

		try
		{
			long FileSize = Files.size(FilePath);
			SendSize(FileSize);
			if (ClientVersion >= 104)
			{
				long MTimeMs = 0L;
				try
				{
					MTimeMs = Files.getLastModifiedTime(FilePath).toMillis();
				}
				catch (IOException ie)
				{
					// leave 0 sentinel
				}
				SendSize(MTimeMs);
			}

			byte[] ReadBuf1 = GetTransferBuffer();
			byte[] ReadBuf2 = new byte[FILE_BUFFERSIZE];

			// try-with-resources guarantees FileReader is closed even if a read/write/compress
			// throws partway through; outer try/finally ensures the executor thread is shut down.
			// Without this, a failure mid-transfer leaves the file handle held, and a retry on
			// the same path can fail because the file is still open.
			ExecutorService Executor = Executors.newSingleThreadExecutor();
			try (InputStream FileReader = Files.newInputStream(FilePath))
			{
				// Prefetch: read first chunk and submit compression in background
				long Remaining = FileSize;
				byte[] ActiveBuf = ReadBuf1;
				byte[] IdleBuf = ReadBuf2;
				int FirstToRead = (int)Math.min(Remaining, FILE_BUFFERSIZE);
				int ActiveLen = 0;
				while (ActiveLen < FirstToRead)
				{
					int N = FileReader.read(ReadBuf1, ActiveLen, FirstToRead - ActiveLen);
					if (N == -1)
					{
						break;
					}
					ActiveLen += N;
				}
				Remaining -= ActiveLen;
				{
					final byte[] FirstBuf = ReadBuf1;
					final int FirstLen = ActiveLen;
					Future<Object[]> PendingComp = Executor.submit(() -> CompressChunk(FirstBuf, FirstLen, ActualType));

					while (true)
					{
						// While current chunk compresses, read the next chunk
						byte[] NextBuf = IdleBuf;
						int NextLen = 0;
						if (Remaining > 0)
						{
							int NextToRead = (int)Math.min(Remaining, FILE_BUFFERSIZE);
							while (NextLen < NextToRead)
							{
								int N = FileReader.read(NextBuf, NextLen, NextToRead - NextLen);
								if (N == -1)
								{
									break;
								}
								NextLen += N;
							}
							Remaining -= NextLen;
						}

						// Wait for current compression
						Object[] CR = PendingComp.get();
						byte[] Compressed = (byte[])CR[0];
						int CompSize = (Integer)CR[1];
						boolean bUseRaw = (Boolean)CR[2];
						int ChunkRead = (Integer)CR[3];
						byte[] SrcBuf = (byte[])CR[4];

						// Submit compression of next chunk while sending current
						if (NextLen > 0)
						{
							final byte[] NB = NextBuf;
							final int NL2 = NextLen;
							PendingComp = Executor.submit(() -> CompressChunk(NB, NL2, ActualType));
						}

						// Send this chunk
						if (bUseRaw)
						{
							byte[] ZeroHdr = {0, 0, 0};
							outputStream.write(ZeroHdr);
							outputStream.write(SrcBuf, 0, ChunkRead);
						}
						else
						{
							byte[] ChunkHdr = {(byte)(CompSize & 0xFF), (byte)((CompSize >> 8) & 0xFF), (byte)((CompSize >> 16) & 0xFF)};
							outputStream.write(ChunkHdr);
							outputStream.write(Compressed, 0, CompSize);
						}
						FileSize -= ChunkRead;

						if (NextLen == 0)
						{
							break;
						}

						// Swap: SrcBuf (just sent) is idle; NextBuf is active (being compressed)
						IdleBuf = SrcBuf;
						ActiveBuf = NextBuf;
						ActiveLen = NextLen;
					}
				}
				outputStream.flush();
			}
			finally
			{
				Executor.shutdown();
			}
		}
		catch (Exception e)
		{
			Log.d(TAG, "FileReadCompressed failed: " + e.toString());
		}
	}

	private String readString()
	{
		// 256 should handle most input, and usually only grow once if not
		int index = 0;
		int capacity = 256;
		byte[] stringBuffer = new byte[capacity];

		int value = -1;
		while (dataRemaining > 0)
		{
			dataRemaining--;
			try
			{
				value = inputStream.read();
				if (value == 0)
				{
					break;
				}

				// grow the buffer if at capacity
				if (index == capacity)
				{
					capacity += 256;
					byte[] newBuffer = new byte[capacity];
					System.arraycopy(stringBuffer, 0, newBuffer, 0, index);
					stringBuffer = newBuffer;
				}
				stringBuffer[index++] = (byte)value;
				if (index >= 65536)
				{
					Log.d(TAG, "readString: maximum string length exceeded");
					ioException = true;
					return "";
				}
			}
			catch (IOException e)
			{
				ioException = true;
				return "";
			}
		}

		// convert from byte array to string as UTF8
		return new String(stringBuffer, 0, index, StandardCharsets.UTF_8);
	}

	private boolean handleCommand(int command)
	{
		String params;
		String dest;

		try
		{
			switch (command)
			{
				case Command_Info:
					LastBaseDir = replacements.get("^ext/");

					if (dataRemaining >= 2) {
						try
						{
							int Lo = inputStream.read();
							int Hi = inputStream.read();
							ClientVersion = (Lo & 0xff) | ((Hi & 0xff) << 8);
							dataRemaining -= 2;
						}
						catch (IOException e)
						{
						}
					}

					byte[] version = new byte[10];
					version[0] = 2;	version[1] = 0;	version[2] = 0;	version[3] = 0;	version[4] = 0;	version[5] = 0;
					version[6] = 0; version[7] = 0;
					int NegotiatedVersion = Math.min(ClientVersion, SERVER_VERSION);
					version[8] = (byte)(NegotiatedVersion & 255);
					version[9] = (byte)(NegotiatedVersion >> 8);
					try
					{
						outputStream.write(version, 0, 10);
						outputStream.flush();
					}
					catch (IOException e)
					{
						Log.d(TAG, "Exception: " + e.toString());
						ioException = true;
						return false;
					}
					catch (Exception e)
					{
						Log.d(TAG, "Exception: " + e.toString());
					}
					return true;

				case Command_Query:
					params = readString();
					if (ioException)
					{
						break;
					}
					CommandQuery(params);
					return true;

				case Command_GetProp:
					params = readString();
					if (ioException)
					{
						break;
					}
					SendResponse(getProp(params));
					return true;

				case Command_SetBaseDir:
					params = readString();
					if (ioException)
					{
						break;
					}
					LastBaseDir = params;
					SendResponse("true");
					return true;

				case Command_DirExists:
					params = readString();
					if (ioException)
					{
						break;
					}
					CommandDirExists(params);
					return true;

				case Command_DirList:
					params = readString();
					if (ioException)
					{
						break;
					}
					CommandDirList(params);
					return true;

				case Command_DirListFlat:
					params = readString();
					if (ioException)
					{
						break;
					}
					CommandDirListFlat(params);
					return true;

				case Command_DirCreate:
					params = readString();
					if (ioException)
					{
						break;
					}
					CommandDirCreate(params);
					return true;

				case Command_DirDelete:
					params = readString();
					if (ioException)
					{
						break;
					}
					CommandDirDelete(params);
					return true;

				case Command_DirDeleteRecurse:
					params = readString();
					if (ioException)
					{
						break;
					}
					CommandDirDeleteRecurse(params);
					return true;

				case Command_FileExists:
					params = readString();
					if (ioException)
					{
						break;
					}
					CommandFileExists(params);
					return true;

				case Command_FileDelete:
					params = readString();
					if (ioException)
					{
						break;
					}
					CommandFileDelete(params);
					return true;

				case Command_FileCopy:
					params = readString();
					if (ioException)
					{
						break;
					}
					dest = readString();
					if (ioException)
					{
						break;
					}
					CommandFileCopy(params, dest);
					return true;

				case Command_FileMove:
					params = readString();
					if (ioException)
					{
						break;
					}
					dest = readString();
					if (ioException)
					{
						break;
					}
					CommandFileMove(params, dest);
					return true;

				case Command_FileRead:
					params = readString();
					if (ioException)
					{
						break;
					}
					CommandFileRead(params);
					return false;

				case Command_FileWrite:
					params = readString();
					if (ioException)
					{
						break;
					}
					CommandFileWrite(params);
					return true;

				case Command_FileWriteCompressed:
					params = readString();
					if (ioException)
					{
						break;
					}
					CommandFileWriteCompressed(params);
					return true;

				case Command_FileWriteHandshake:
					{
						byte[] timestampData = new byte[8];
						int readBytes = 0;
						try
						{
							readBytes = inputStream.read(timestampData, 0, 8);
						}
						catch (IOException e)
						{
							ioException = true;
						}
						if (ioException || readBytes != 8)
						{
							break;
						}
						dataRemaining -= 8;
						params = readString();
						if (ioException)
						{
							break;
						}
						CommandFileWriteHandshake(timestampData, params);
					}
					return true;

				case Command_FileWriteCompressedHandshake:
					{
						byte[] timestampData = new byte[8];
						int readBytes = 0;
						try
						{
							readBytes = inputStream.read(timestampData, 0, 8);
						}
						catch (IOException e)
						{
							ioException = true;
						}
						if (ioException || readBytes != 8)
						{
							break;
						}
						dataRemaining -= 8;
						params = readString();
						if (ioException)
						{
							break;
						}
						CommandFileWriteCompressedHandshake(timestampData, params);
					}
					return true;

				case Command_FileReadCompressed:
					params = readString();
					if (ioException)
					{
						break;
					}
					CommandFileReadCompressed(params);
					return true;

				case Command_FileWriteNull:
					params = readString();
					if (ioException)
					{
						break;
					}
					CommandFileWriteNull(params);
					return true;

				case Command_QueryStorage:
					params = readString();
					if (ioException)
					{
						break;
					}
					CommandQueryStorage(params);
					return true;

				case Command_SetMTime:
					{
						byte[] mtimeData = new byte[8];
						int readBytes = 0;
						try
						{
							readBytes = inputStream.read(mtimeData, 0, 8);
						}
						catch (IOException e)
						{
							ioException = true;
						}
						if (ioException || readBytes != 8)
						{
							break;
						}
						dataRemaining -= 8;
						params = readString();
						if (ioException)
						{
							break;
						}
						CommandSetMTime(mtimeData, params);
					}
					return true;
			}
			return false;
		}
		catch (Exception e)
		{
			// H3 fix: handler bodies don't catch unchecked exceptions (NPE, IndexOOB, OOM, etc.).
			// Without this, a buggy handler propagates to run()'s outer catch (which only catches
			// IOException) and the entire server thread dies — the app then can't accept new
			// connections until restarted. Mark the connection as dead so run() drops it and
			// loops back to accept(), preserving server availability.
			Log.e(TAG, "Unexpected exception in handleCommand(" + command + "): " + e.toString(), e);
			ioException = true;
			return false;
		}
		finally
		{
			ReturnBuffers();
		}
	}

	public void run()
	{
		boolean bRunning = true;

		String serverIP = bLocalConnection ? "localhost" : ipAddress;
		if (serverIP.equals(""))
		{
			Log.d(TAG, "Unable to start remote file server for WiFi");
			return;
		}

		Log.d(TAG, "Starting remote file server " + packageName);
		ServerSocket serverSocket = null;
		try
		{
			serverSocket = new ServerSocket();
			serverSocket.setSoTimeout(ACCEPT_TIMEOUT);
//			Log.d(TAG, "Current recv buffer size: " + serverSocket.getReceiveBufferSize().toString());
			serverSocket.setReceiveBufferSize(65536 * 16);
			serverSocket.bind(new InetSocketAddress(serverIP, serverPort));

			while (bRunning && !Thread.currentThread().isInterrupted())
			{
				TryReleaseBuffersIfIdle();
				ioException = false;
				Log.d(TAG, "Starting server listen: " + serverPort);
				Socket socket = null;
				while (true)
				{
					try
					{
						Socket waitSocket = serverSocket.accept();
						socket = waitSocket;
						// SO_RCVBUF is inherited from ServerSocket.setReceiveBufferSize above;
						// only the send buffer and NoDelay need to be set per accepted socket.
						socket.setSendBufferSize(65536 * 16);
						socket.setTcpNoDelay(true);
						break;
					}
					catch (InterruptedIOException e1)
					{
						if (Thread.currentThread().isInterrupted())
						{
							bRunning = false;
							break;
						}
					}
					catch (SocketException e1)
					{
						if (Thread.currentThread().isInterrupted())
						{
							bRunning = false;
							break;
						}
					}
					catch (IOException e1)
					{
					}
				}
				if (!bRunning)
				{
					break;
				}
				if (socket == null)
				{
					continue;
				}
				Log.d(TAG, "Client connected: " + socket.toString());

				outputStream = new BufferedOutputStream(socket.getOutputStream());
				inputStream = new BufferedInputStream(socket.getInputStream());

				// process commands
				byte[] commandHeader = new byte[8];
				while (!ioException && !Thread.currentThread().isInterrupted())
				{
					int readBytes;
					try
					{
						int headerRead = 0;
						while (headerRead < 8)
						{
							int n = inputStream.read(commandHeader, headerRead, 8 - headerRead);
							if (n == -1)
							{
								readBytes = -1;
								break;
							}
							headerRead += n;
						}
						readBytes = headerRead > 0 ? headerRead : -1;
					}
					catch (IOException e1)
					{
						break;
					}
					if (readBytes == -1)
					{
						break;
					}
					if (readBytes >= 8)
					{
						int command = commandHeader[0]  + (commandHeader[1] << 8);
						long datasize = ((long)commandHeader[2] & 0xff) + (((long)commandHeader[3] & 0xff) << 8) +
								(((long)commandHeader[4] & 0xff) << 16) + (((long)commandHeader[5] & 0xff) << 24) +
								(((long)commandHeader[6] & 0xff) << 32) + (((long)commandHeader[7] & 0xff) << 40);

//Log.d(TAG, "Command: " + command);

						// handle termination request
						if (command == Command_Terminate)// && datasize == 0)
						{
							bRunning = false;
							break;
						}

						// handle close request
						if (command == Command_Close)// && datasize == 0)
						{
							break;
						}

						// handle other commands
						dataRemaining = datasize;
						if (!handleCommand(command))
						{
						}

						// ignore remaining data
						if (!ioException && dataRemaining > 0)
						{
							try
							{
								long skipRemaining = dataRemaining;
								while (skipRemaining > 0)
								{
									long skipped = inputStream.skip(skipRemaining);
									if (skipped <= 0)
									{
										break;
									}
									skipRemaining -= skipped;
								}
							}
							catch (IOException skipEx)
							{
								Log.d(TAG, "Skip failed, closing: " + skipEx.toString());
								break;
							}
						}
					}
				}

				// close connection and listen again
				try
				{
					socket.close();
				}
				catch (IOException e5)
				{
				}

				Log.d(TAG, "Client connection closed");
			}
		}
		catch (IOException e)
		{
			Log.d(TAG, "Server Exception: " + e.toString());
		}
		finally
		{
			if (serverSocket != null)
			{
				try
				{
					serverSocket.close();
				}
				catch (Exception sse)
				{
				}
			}
		}

		Log.d(TAG, "Server terminated " + packageName);
	}

	public native int nativeOodleMemSizeNeeded(int compressor, int rawLen);
	public native int nativeCreateFile(String filename, int bufferSize, boolean bUSB);
	public native int nativeWrite(int handle, byte[] buffer, int bytes);
	public native int nativeCloseFile(int handle, boolean bUSB);
	public native int nativeOodleDecompress(byte[] compbuffer, int compsize, int handle, int decompsize, boolean bUSB);

//	static
//	{
//		System.loadLibrary("fileserver");
//	}
}
