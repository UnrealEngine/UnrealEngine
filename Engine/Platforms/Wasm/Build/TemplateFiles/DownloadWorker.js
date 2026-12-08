// @todo differentiate between file and dir

async function HasFile(dirHandle, filename) {
	for await (const [key, value] of dirHandle.entries()) {
		if (key == filename) {
			return true;
		}
	}
	return false;

}

async function GetDirAndFilenameForPath(path, createDirs) {

	const components = path.split("/");
	let len = components.length;
	dirHandle = await navigator.storage.getDirectory();
	for (let i = 0; i < len - 1; i++) {
		if (!createDirs && !await HasFile(dirHandle, components[i])) {
			return null;
		}
		dirHandle = await dirHandle.getDirectoryHandle(components[i], { create: createDirs });
	}

	filename = components[len - 1];
	return { dirHandle, filename };
}

async function PullDownFile(url) {

	const bCreate = true;
	dirAndFile = await GetDirAndFilenameForPath(url, bCreate);
	const fileHandle = await dirAndFile.dirHandle.getFileHandle(dirAndFile.filename, { create: bCreate });
	const accessHandle = await fileHandle.createSyncAccessHandle();
	console.log("Downloading " + url + "...");

	try {

		const response = await fetch(url);
		const reader = response.body.getReader();
		let total = 0;
		while (true) {
			const { done, value } = await reader.read();
			if (done) {
				accessHandle.flush();
				break;
			}
			total += accessHandle.write(value, { at: total });
			//total += value.length;
		}
	}
	catch (error) {
		console.error("   ... failed to get " + url + " , error- " + error);
		return false;
	}
	finally {

	}

	accessHandle.close();
	console.log("   ... done!");
	return true;
}

async function* getFilesRecursively(entry) {
	if (entry.kind === "file") {
		const file = await entry.getFile();
		if (file !== null) {
			file.relativePath = "" + entry;
			yield file;
		}

	} else if (entry.kind === "directory") {
		for await (const handle of entry.values()) {
			yield* getFilesRecursively(handle);
		}
	}
}

async function List() {
	const opfsRoot = await navigator.storage.getDirectory();
	for await (const fileHandle of getFilesRecursively(opfsRoot)) {
		console.log(fileHandle);
	}
}

async function ReadFileToBuffer(filename) {
	const opfsRoot = await navigator.storage.getDirectory();
	if (await HasFile(opfsRoot, filename) == false) {
		console.log("Couldn't find " + filename);
		return null;
	}

	try {
		const fileHandle = await opfsRoot.getFileHandle(filename, { create: false });
		const accessHandle = await fileHandle.createSyncAccessHandle();
		const fileSize = accessHandle.getSize();
		const contents = new ArrayBuffer(fileSize);
		const buffer = new DataView(contents);
		const readBuffer = accessHandle.read(buffer, { at: 0 });
		accessHandle.close();
		return contents;
	}
	catch (error) {
		console.log("Couldn't open " + filename);
	}
	return null;
}


async function WriteBufferToFile(contents, filename) {
	const opfsRoot = await navigator.storage.getDirectory();
	const fileHandle = await opfsRoot.getFileHandle(filename, { create: true });
	const accessHandle = await fileHandle.createSyncAccessHandle();
	accessHandle.write(contents, { at: 0 });
	accessHandle.close();
}

async function FindExistingFiles() {

	existingFiles = new Map();
	var contentsBuffer = await ReadFileToBuffer("_DownloadedFiles.json");
	if (contentsBuffer == null) {
		return existingFiles;
	}

	contents = new TextDecoder().decode(contentsBuffer);

	// convert to a dictionary
	parsedJson = JSON.parse(contents);
	manifestFiles = parsedJson.Files;
	for (i in manifestFiles) {
		file = manifestFiles[i];
		existingFiles.set(file.Path, file.Timestamp);
	}

	return existingFiles;
}

async function GetFiles() {
	var existingFiles = await FindExistingFiles()
	await PullDownFile("_FilesManifest.json");
	var contentsBuffer = await ReadFileToBuffer("_FilesManifest.json");
	if (contentsBuffer == null) {

		console.log("Unable to get manifest, aborting everything");

	}

	contents = new TextDecoder().decode(contentsBuffer);

	// convert to a dictionary
	parsedJson = JSON.parse(contents);
	manifestFiles = parsedJson.Files;
	filesToDownload = new Array();
	console.log("Enumerating Files to Download");
	for (i in manifestFiles) {
		file = manifestFiles[i];
		var filePath = file.Path;
		timestamp = file.Timestamp;
		// don't pull down any of the root files for now

		filePath = filePath.replaceAll("\\", "/"); // Normalize path
		if (filePath.includes("/") || filePath.includes("\\")) {
			dirAndFile = await GetDirAndFilenameForPath(filePath, false);
			if (dirAndFile == null) {

				filesToDownload.push(filePath);
				console.log(filePath);
			}
			else {
				existingTimestamp = existingFiles.get(filePath);

				// 				if (existingTimestamp != null)
				// 				{
				// 					console.log("timestamp " + existingTimestamp + " vs " + timestamp);
				// 				}

				const bCheckTimestamp = false;
				if (existingTimestamp != timestamp || !bCheckTimestamp) {
					filesToDownload.push(filePath);
					console.log(filePath);
				}
			}
		}

	}

	console.log(`Downloading ${filesToDownload.length} files.`);

	var downloads = [];
	for (i in filesToDownload) {
		downloads.push(PullDownFile(filesToDownload[i]));
	}

	await Promise.all(downloads);

	await WriteBufferToFile(contentsBuffer, "_DownloadedFiles.json");
	self.postMessage("Downloaded all files");

}

GetFiles()

//List()