#include "stdafx.h"
#include <stdio.h>
#include <vector>
#include "NativeHost.h"
#include "jsonla.h"
#include "utf8.h"

Pipe::Pipe()
{
	readHandle = INVALID_HANDLE_VALUE;
	writeHandle = INVALID_HANDLE_VALUE;
    saAttr.nLength = sizeof(SECURITY_ATTRIBUTES);
    saAttr.bInheritHandle = TRUE;
    saAttr.lpSecurityDescriptor = NULL;
}
bool Pipe::init()
{
	//we use anonymous pipes because the child process inherits this and keeps them open until it exits
	//if the DM is starting from scratch then these handles will keep open until the DM exists
	if(!CreatePipe(&readHandle, &writeHandle, &saAttr, 0)){
		readHandle = INVALID_HANDLE_VALUE;
		writeHandle = INVALID_HANDLE_VALUE;
		printf("error creating pipe: %d\n", GetLastError());
        return false;
    }

    return true;
}
void Pipe::close()
{
	if(readHandle != INVALID_HANDLE_VALUE && readHandle != NULL){
		CloseHandle(readHandle);
		readHandle = INVALID_HANDLE_VALUE;
	}
	if(writeHandle != INVALID_HANDLE_VALUE && writeHandle != NULL){
		CloseHandle(writeHandle);
		writeHandle = INVALID_HANDLE_VALUE;
	}
}


OutputPipe::OutputPipe() : Pipe()
{
    readFlags = 0 | PIPE_ACCESS_INBOUND;
    writeFlags = FILE_FLAG_OVERLAPPED | FILE_ATTRIBUTE_NORMAL;
}
bool OutputPipe::write(const char* data, DWORD dataLen)
{
    if(writeHandle == INVALID_HANDLE_VALUE){
        printf("cannot write to invalid handle: %d\n", GetLastError());
        return false;
    }

    DWORD dwWritten;
    BOOL bSuccess = WriteFile(writeHandle, data, dataLen, &dwWritten, NULL);
    if(bSuccess && (dwWritten==dataLen)){
        return true;
    }
    else if(!bSuccess){
        printf("write failed: %d\n", GetLastError());
    }
    return false;
}


InputPipe::InputPipe() : Pipe()
{
    readFlags = FILE_FLAG_OVERLAPPED | PIPE_ACCESS_INBOUND;
    writeFlags = 0 | FILE_ATTRIBUTE_NORMAL;
}
bool InputPipe::dataAvailable(int timeout){
    DWORD dwAvail;
	const int intrvl = 200;
    for(int totalSleep=0; totalSleep <= timeout; totalSleep+=intrvl){
        BOOL success = PeekNamedPipe(readHandle, NULL, NULL, NULL, &dwAvail, NULL);
        if( success && dwAvail > 0 ){ return true; }
        //if we didn't get anything then wait
        Sleep(intrvl);
    }
    return false;
}
bool InputPipe::read(char* readBuf, int bufLen, DWORD& dwRead)
{
    if(readHandle == INVALID_HANDLE_VALUE){
        printf("cannot read from invalid handle: %d\n", GetLastError());
        return false;
    }

    BOOL bSuccess = ReadFile(readHandle, readBuf, bufLen, &dwRead, NULL);
    if(!bSuccess){
        printf("read failed: %d\n", GetLastError());
        return false;
    }

    return true;
}

Process::Process()
{
	ZeroMemory(&procInfo, sizeof(procInfo));
}

bool Process::create(HANDLE &hStdIN, HANDLE &hStdOUT, std::string exe, std::string args, std::string workDir)
{
    STARTUPINFOW startupInfo;

    ZeroMemory( &startupInfo, sizeof(STARTUPINFOW) );
    ZeroMemory( &procInfo, sizeof(PROCESS_INFORMATION) );

    startupInfo.cb = sizeof(STARTUPINFOW);
    startupInfo.dwFlags = STARTF_USESTDHANDLES;

    startupInfo.hStdInput = hStdIN;
    startupInfo.hStdOutput = hStdOUT;
    startupInfo.hStdError = hStdOUT;

	args = "\"" + exe + "\" " + args;

	//is the client a bat file?
	std::string ext = ".bat";
	if(exe.size() >= ext.size() &&
		exe.compare(exe.size() - ext.size(), ext.size(), ext) == 0)
	{
		args = "cmd.exe /s/c \"" + args + "\"";
	}

	DWORD processFlags = CREATE_NO_WINDOW | CREATE_UNICODE_ENVIRONMENT;

    BOOL bSuccess = CreateProcessW(
		NULL,
        const_cast<wchar_t *>(utf8::widen(args).c_str()),            // command line
        NULL,								// process security attributes
        NULL,								// primary thread security attributes
        TRUE,								// handles are inherited
        processFlags,						// creation flags
        NULL,								// use parent's environment
        utf8::widen(workDir).c_str(),		// working directory
        &startupInfo,						// STARTUPINFO pointer
        &procInfo							// receives PROCESS_INFORMATIN
    );
	
	// The parent no longer needs the pipe ends inherited by the child.
	if(hStdIN != NULL && hStdIN != INVALID_HANDLE_VALUE){
		CloseHandle(hStdIN);
		hStdIN = INVALID_HANDLE_VALUE;
	}
	if(hStdOUT != NULL && hStdOUT != INVALID_HANDLE_VALUE){
		CloseHandle(hStdOUT);
		hStdOUT = INVALID_HANDLE_VALUE;
	}
	if(procInfo.hThread != NULL && procInfo.hThread != INVALID_HANDLE_VALUE){
		CloseHandle(procInfo.hThread);
		procInfo.hThread = NULL;
	}

    if(!bSuccess){
        printf("process creation failed: %d\n", GetLastError());
        return false;
    }

    return true;
}

void Process::close(bool terminate)
{
	if(procInfo.hProcess != NULL && procInfo.hProcess != INVALID_HANDLE_VALUE){
		if(terminate){
			TerminateProcess(procInfo.hProcess, 0);
		}
		CloseHandle(procInfo.hProcess);
		procInfo.hProcess = NULL;
	}
	if(procInfo.hThread != NULL && procInfo.hThread != INVALID_HANDLE_VALUE){
		CloseHandle(procInfo.hThread);
		procInfo.hThread = NULL;
	}
}

NativeHost::NativeHost(std::string manifestPath, std::string extensionId) :
    process(),
    hostStdIN(),
    hostStdOUT(),
    manifPath(manifestPath),
    extId(extensionId),
    hostPath("")
{}

bool NativeHost::init()
{
    initHostPath();

    bool success = true;
    success &= hostStdIN.init();
    success &= hostStdOUT.init();

    if(!success){
        return false;
    }

	//todo: this is for firefox, chrome sends extId + window id
    std::string args = "\"" + manifPath + "\" " + extId;

    success = process.create(hostStdIN.readHandle, hostStdOUT.writeHandle, hostPath, args, hostDir);

    return success;

}

void NativeHost::initHostPath()
{
	using namespace ggicci;

    hostPath = "";
    hostDir = "";
    std::ifstream file(utf8::widen(manifPath.c_str()));
    std::string fileStr = "";
    std::string tmp;

    while (std::getline(file, tmp)){ fileStr += tmp; }
    if(fileStr.length() == 0){
		return;
    }

	std::string path;

	try{
		Json manifJson = Json::Parse(fileStr.c_str());
		path = manifJson["path"].AsString();
	}catch(...){
		return;
	}

    char mDrive[_MAX_DRIVE], mDir[_MAX_DIR], mFilename[_MAX_FNAME], mExt[_MAX_EXT];
    _splitpath_s(manifPath.c_str(), mDrive, _MAX_DRIVE, mDir, _MAX_DIR, mFilename, _MAX_FNAME, mExt, _MAX_EXT);

    char pDrive[_MAX_DRIVE], pDir[_MAX_DIR], pFilename[_MAX_FNAME], pExt[_MAX_EXT];
    _splitpath_s(path.c_str(), pDrive, _MAX_DRIVE, pDir, _MAX_DIR, pFilename, _MAX_FNAME, pExt, _MAX_EXT);

	
    // if host path is relative
    if(strcmp(pDrive, "") == 0){
        hostPath.append(mDrive).append(mDir).append(path);
        hostDir.append(mDrive).append(mDir);
    }
    // if path is absolute
    else{
        hostPath.append(path);
        hostDir.append(pDrive).append(pDir);
    }
	

}

static bool readNativeHostBytes(InputPipe &pipe, char *buffer, DWORD length,
	DWORD startTick, DWORD timeout)
{
	DWORD totalRead = 0;
	while(totalRead < length)
	{
		DWORD available = 0;
		if(!PeekNamedPipe(pipe.readHandle, NULL, 0, NULL, &available, NULL))
		{
			printf("native host pipe inspection failed: %d\n", GetLastError());
			return false;
		}
		if(available == 0)
		{
			if(GetTickCount() - startTick >= timeout)
			{
				printf("native host response timed out\n");
				return false;
			}
			Sleep(10);
			continue;
		}

		DWORD remaining = length - totalRead;
		DWORD chunkSize = available < remaining ? available : remaining;
		DWORD bytesRead = 0;
		if(!pipe.read(buffer + totalRead, static_cast<int>(chunkSize), bytesRead) ||
			bytesRead == 0)
		{
			return false;
		}
		totalRead += bytesRead;
	}
	return true;
}

bool NativeHost::sendMessage(const char* json, int timeout, std::string *response)
{
	if(response){
		response->clear();
	}

	int jsonLen = static_cast<int>(strlen(json));
	int dataLen = jsonLen + 4;
	std::vector<char> data(dataLen);

	// Native messaging protocol requires message length as a 4-byte integer prepended to the JSON string.
	data[0] = char((jsonLen >> 0) & 0xFF);
	data[1] = char((jsonLen >> 8) & 0xFF);
	data[2] = char((jsonLen >> 16) & 0xFF);
	data[3] = char((jsonLen >> 24) & 0xFF);
	for(int i=0; i<jsonLen; i++){
		data[i+4] = json[i];
	}

	if(!hostStdIN.write(&data[0], dataLen)){
		return false;
	}

	BYTE lengthData[4];
	DWORD startTick = GetTickCount();
	DWORD timeoutMillis = timeout > 0 ? static_cast<DWORD>(timeout) : 0;
	if(!readNativeHostBytes(hostStdOUT, reinterpret_cast<char *>(lengthData),
		static_cast<DWORD>(sizeof(lengthData)), startTick, timeoutMillis))
	{
		return false;
	}

	DWORD responseLen =
		static_cast<DWORD>(lengthData[0]) |
		(static_cast<DWORD>(lengthData[1]) << 8) |
		(static_cast<DWORD>(lengthData[2]) << 16) |
		(static_cast<DWORD>(lengthData[3]) << 24);
	if(responseLen > NATIVEHOST_MAX_MESSAGE_SIZE){
		printf("native host response is too large: %lu\n", responseLen);
		return false;
	}

	std::vector<char> responseData(responseLen);
	if(responseLen > 0 && !readNativeHostBytes(hostStdOUT, &responseData[0],
		responseLen, startTick, timeoutMillis))
	{
		return false;
	}
	if(response){
		response->assign(responseData.begin(), responseData.end());
	}

#ifdef _DEBUG
	// Return if we are in a console-less app.
	if(!GetConsoleWindow()){
		return true;
	}
	DWORD dwWritten;
	responseData.push_back('\n');
	HANDLE hParentStdOut = GetStdHandle(STD_OUTPUT_HANDLE);
	bool success = WriteFile(hParentStdOut, &responseData[0],
		static_cast<DWORD>(responseData.size()), &dwWritten, NULL) != FALSE;
	if(!success){
		printf("redirecting failed: %d\n", GetLastError());
		return false;
	}
#endif

	return true;
}
void NativeHost::waitForOutput(int timeout)
{
	hostStdOUT.dataAvailable(timeout);
}
void NativeHost::readAll()
{
	DWORD dwRead;
    CHAR chBuf[BUF2K];
	while(hostStdOUT.dataAvailable(0)){
		hostStdOUT.read(chBuf, BUF2K, dwRead);
	}
}
void NativeHost::close(bool terminateProcess)
{
    hostStdIN.close();
    hostStdOUT.close();
    process.close(terminateProcess);
}

