#include "doctor.h"

#include <windows.h>
#include <winioctl.h>
#include <cfgmgr32.h>
#include <devpkey.h>
#include <msi.h>
#include <usb.h>
#include <usbioctl.h>
#include <usbiodef.h>

#include <array>
#include <cstdio>
#include <string>
#include <vector>

#include "../common/ids.h"
#include "../common/settings.h"
#include "../common/usbpath.h"
#include "../common/vcamreg.h"
#include "doctorlogic.h"

namespace {

using ps5cam::doctor::Version;

constexpr wchar_t kServiceName[] = L"PS5CameraService";
constexpr wchar_t kServiceKey[] = L"SYSTEM\\CurrentControlSet\\Services\\PS5CameraService";
constexpr wchar_t kZipRegistration[] = L"SOFTWARE\\Microsoft\\Windows\\CurrentVersion\\Uninstall\\PS5Camera";
constexpr wchar_t kMsiUpgradeCode[] = L"{51A018EE-D582-4CF1-BDBA-D278E34380B4}";
constexpr int kInventoryIssue = 2, kCaptureIssue = 3;

std::wstring RegistryString(const wchar_t* key, const wchar_t* value, LSTATUS* status = nullptr)
{
    wchar_t result[32768] = {};
    DWORD bytes = sizeof(result);
    const LSTATUS read = RegGetValueW(HKEY_LOCAL_MACHINE, key, value, RRF_RT_REG_SZ | RRF_RT_REG_EXPAND_SZ |
            RRF_SUBKEY_WOW6464KEY, nullptr, result, &bytes);
    if (status) *status = read;
    return read == ERROR_SUCCESS ? result : L"";
}

std::wstring ModulePath()
{
    wchar_t path[32768] = {};
    const DWORD length = GetModuleFileNameW(nullptr, path, static_cast<DWORD>(std::size(path)));
    return length && length < std::size(path) ? std::wstring(path, length) : L"";
}

std::wstring DirectoryOf(const std::wstring& path)
{
    const auto slash = path.find_last_of(L"\\/");
    return slash == std::wstring::npos ? L"" : path.substr(0, slash);
}

std::wstring Join(const std::wstring& folder, const wchar_t* name)
{
    return folder.empty() ? L"" : folder + L"\\" + name;
}

std::wstring ServiceImagePath()
{
    std::wstring path = RegistryString(kServiceKey, L"ImagePath");
    if (path.empty()) return {};
    if (path.front() == L'"') {
        const auto end = path.find(L'"', 1);
        return end == std::wstring::npos ? L"" : path.substr(1, end - 1);
    }
    // Releases quote the executable. Also accept an older unquoted executable with no arguments.
    return path.size() >= 4 && _wcsicmp(path.c_str() + path.size() - 4, L".exe") == 0 ? path : L"";
}

std::wstring RegisteredDll(const wchar_t* clsid, LSTATUS* status)
{
    const std::wstring key = std::wstring(L"SOFTWARE\\Classes\\CLSID\\") + clsid + L"\\InprocServer32";
    return RegistryString(key.c_str(), nullptr, status);
}

// Report local inventory only. Reject mapped drives, UNC paths and redirection through reparse points.
enum class LocalFile { Present, Missing, Unavailable };

LocalFile InspectLocalFile(const std::wstring& path)
{
    if (path.empty()) return LocalFile::Missing;
    if (path.size() < 4 || path[1] != L':' || path[2] != L'\\' ||
        path.find_first_of(L":/", 3) != std::wstring::npos || GetDriveTypeW(path.substr(0, 3).c_str()) != DRIVE_FIXED)
        return LocalFile::Unavailable;
    for (size_t offset = 3; offset < path.size();) {
        const auto slash = path.find(L'\\', offset);
        const auto end = slash == std::wstring::npos ? path.size() : slash;
        const auto component = path.substr(offset, end - offset);
        if (component.empty() || component.back() == L'.' || component.back() == L' ')
            return LocalFile::Unavailable;
        const DWORD attributes = GetFileAttributesW(path.substr(0, end).c_str());
        if (attributes == INVALID_FILE_ATTRIBUTES) {
            const DWORD error = GetLastError();
            return error == ERROR_FILE_NOT_FOUND || error == ERROR_PATH_NOT_FOUND ?
                LocalFile::Missing : LocalFile::Unavailable;
        }
        if (attributes & FILE_ATTRIBUTE_REPARSE_POINT) return LocalFile::Unavailable;
        if (slash == std::wstring::npos)
            return attributes & FILE_ATTRIBUTE_DIRECTORY ? LocalFile::Unavailable : LocalFile::Present;
        offset = slash + 1;
    }
    return LocalFile::Unavailable;
}

std::optional<Version> FileVersion(const std::wstring& path)
{
    DWORD unused = 0;
    const DWORD bytes = GetFileVersionInfoSizeW(path.c_str(), &unused);
    if (!bytes) return std::nullopt;
    std::vector<BYTE> resource(bytes);
    if (!GetFileVersionInfoW(path.c_str(), 0, bytes, resource.data())) return std::nullopt;
    VS_FIXEDFILEINFO* info = nullptr;
    UINT size = 0;
    if (!VerQueryValueW(resource.data(), L"\\", reinterpret_cast<void**>(&info), &size) ||
        size < sizeof(*info) || info->dwSignature != 0xfeef04bd)
        return std::nullopt;
    return Version{HIWORD(info->dwFileVersionMS), LOWORD(info->dwFileVersionMS),
        HIWORD(info->dwFileVersionLS), LOWORD(info->dwFileVersionLS)};
}

void PrintVersion(const char* label, const Version& version)
{
    std::printf("%s: %u.%u.%u", label, version[0], version[1], version[2]);
    if (version[3]) std::printf(".%u", version[3]);
    std::printf("\n");
}

struct Versions {
    std::optional<Version> reference;
    bool issue = false, mismatch = false;

    void Add(const char* label, const Version& version)
    {
        PrintVersion(label, version);
        if (!reference) reference = version;
        else if (*reference != version) mismatch = true;
    }

    void AddFile(const char* label, const std::wstring& path, bool installed = true)
    {
        const LocalFile file = InspectLocalFile(path);
        if (file == LocalFile::Present) {
            if (const auto version = FileVersion(path)) {
                if (installed) Add(label, *version);
                else PrintVersion(label, *version);
                return;
            }
            std::printf("%s: no readable file version\n", label);
        } else std::printf("%s: %s\n", label, file == LocalFile::Missing ? "missing" : "not a readable local file");
        issue |= installed;
    }
};

std::wstring ReportMsi(Versions* versions, bool* installed)
{
    std::wstring location;
    for (DWORD i = 0; i < 32; ++i) {
        wchar_t product[39] = {};
        const UINT error = MsiEnumRelatedProductsW(kMsiUpgradeCode, 0, i, product);
        if (error == ERROR_NO_MORE_ITEMS) {
            if (!i) std::puts("MSI registration: absent");
            return location;
        }
        if (error != ERROR_SUCCESS) {
            std::printf("MSI registration: unavailable (error %u)\n", error);
            versions->issue = true;
            return location;
        }
        *installed = true;
        wchar_t value[32768] = {};
        DWORD length = static_cast<DWORD>(std::size(value));
        const UINT read = MsiGetProductInfoW(product, INSTALLPROPERTY_VERSIONSTRING, value, &length);
        const auto version = read == ERROR_SUCCESS ? ps5cam::doctor::ParseVersion(value) : std::nullopt;
        if (version) versions->Add("MSI registration", *version);
        else {
            std::puts("MSI registration: version unavailable");
            versions->issue = true;
        }
        length = static_cast<DWORD>(std::size(value));
        if (location.empty() && MsiGetProductInfoW(product, INSTALLPROPERTY_INSTALLLOCATION, value, &length) == ERROR_SUCCESS)
            location = value;
        if (i == 1) {
            std::puts("installation issue: multiple related MSI product registrations");
            versions->issue = true;
        }
    }
    return location;
}

void ReportPackageFile(const std::wstring& folder, Versions* versions)
{
    const auto path = Join(folder, L"version.txt");
    const LocalFile file = InspectLocalFile(path);
    if (file == LocalFile::Missing) {
        std::puts("installed version.txt: absent");
        return;
    }
    FILE* input = nullptr;
    char line[64] = {};
    std::wstring value;
    if (file == LocalFile::Present && !_wfopen_s(&input, path.c_str(), L"rb")) {
        if (std::fgets(line, sizeof(line), input)) {
            for (const char* p = line; *p && *p != '\r' && *p != '\n'; ++p)
                value += static_cast<wchar_t>(*p);
        }
        std::fclose(input);
    }
    if (const auto version = ps5cam::doctor::ParseVersion(value)) versions->Add("installed version.txt", *version);
    else {
        std::puts("installed version.txt: version unavailable");
        versions->issue = true;
    }
}

bool ReportVersions(const std::wstring& cliPath)
{
    Versions versions;
    bool msiInstalled = false;
    const std::wstring msiFolder = ReportMsi(&versions, &msiInstalled);
    LSTATUS zipStatus = ERROR_SUCCESS;
    const auto zipText = RegistryString(kZipRegistration, L"DisplayVersion", &zipStatus);
    const auto zipVersion = ps5cam::doctor::ParseVersion(zipText);
    if (zipStatus == ERROR_FILE_NOT_FOUND || zipStatus == ERROR_PATH_NOT_FOUND) {
        std::puts("ZIP registration: absent");
    } else {
        if (zipVersion) versions.Add("ZIP registration", *zipVersion);
        else {
            std::puts("ZIP registration: version unavailable");
            versions.issue = true;
        }
        if (msiInstalled && zipStatus == ERROR_SUCCESS) {
            std::puts("installation issue: both MSI and ZIP registrations are present");
            versions.issue = true;
        }
    }

    const auto service = ServiceImagePath();
    auto folder = DirectoryOf(service);
    if (folder.empty()) folder = msiFolder;
    if (folder.empty()) folder = RegistryString(kZipRegistration, L"InstallLocation");
    if (folder.empty()) {
        wchar_t programFiles[32768] = {};
        const DWORD length = GetEnvironmentVariableW(L"ProgramFiles", programFiles, static_cast<DWORD>(std::size(programFiles)));
        if (length && length < std::size(programFiles)) folder = Join(programFiles, L"PS5Camera");
    }
    while (!folder.empty() && folder.back() == L'\\') folder.pop_back();
    ReportPackageFile(folder, &versions);
    if (msiInstalled || zipStatus == ERROR_SUCCESS || !service.empty()) {
        versions.AddFile("installed service EXE", Join(folder, L"ps5cam-svc.exe"));
        versions.AddFile("installed tray EXE", Join(folder, L"ps5cam-tray.exe"));
        versions.AddFile("installed CLI EXE", Join(folder, L"ps5cam-ctl.exe"));
        versions.AddFile("installed device MFT DLL", Join(folder, L"ps5cam-dmft.dll"));
        versions.AddFile("installed virtual camera DLL", Join(folder, L"ps5cam-vcam.dll"));
    } else std::puts("installed payload: no service or package registration found");

    if (!service.empty() && _wcsicmp(service.c_str(), Join(folder, L"ps5cam-svc.exe").c_str()) != 0)
        versions.AddFile("registered service EXE", service);
    for (const auto& entry : {std::pair{ps5cam::kDmftClsidString, L"ps5cam-dmft.dll"},
             std::pair{ps5cam::kSourceClsidString, L"ps5cam-vcam.dll"}}) {
        const bool mft = wcscmp(entry.first, ps5cam::kDmftClsidString) == 0;
        const char* label = mft ? "registered device MFT" : "registered virtual camera source";
        LSTATUS status = ERROR_SUCCESS;
        const auto path = RegisteredDll(entry.first, &status);
        if (status != ERROR_SUCCESS) {
            const bool missing = status == ERROR_FILE_NOT_FOUND || status == ERROR_PATH_NOT_FOUND;
            std::printf("%s: %s\n", label, missing ? "absent" : "unavailable");
            if (!missing || msiInstalled || zipStatus == ERROR_SUCCESS || !service.empty()) versions.issue = true;
        } else if (_wcsicmp(path.c_str(), Join(folder, entry.second).c_str()) == 0)
            std::printf("%s: uses the installed DLL\n", label);
        else
            versions.AddFile(label, path);
    }
    const auto installedCli = Join(folder, L"ps5cam-ctl.exe");
    const bool runningInstalledCli = !installedCli.empty() && _wcsicmp(cliPath.c_str(), installedCli.c_str()) == 0;
    versions.AddFile("running CLI EXE", cliPath, runningInstalledCli);
    if (!cliPath.empty() && !runningInstalledCli)
        std::puts("running CLI location: outside the installed CLI path");
    if (versions.mismatch)
        std::puts("version mismatch: installed files and package metadata disagree. Reinstall one complete matching package.");
    return versions.issue || versions.mismatch;
}

bool ReportService()
{
    SC_HANDLE manager = OpenSCManagerW(nullptr, nullptr, SC_MANAGER_CONNECT);
    SC_HANDLE service = manager ? OpenServiceW(manager, kServiceName, SERVICE_QUERY_STATUS) : nullptr;
    if (!service) {
        const DWORD error = GetLastError();
        if (manager) CloseServiceHandle(manager);
        if (error == ERROR_SERVICE_DOES_NOT_EXIST) std::puts("service: not installed");
        else std::printf("service: state unavailable (error %lu)\n", error);
        return false;
    }

    SERVICE_STATUS status = {};
    const BOOL read = QueryServiceStatus(service, &status);
    if (!read) std::printf("service: state unavailable (error %lu)\n", GetLastError());
    CloseServiceHandle(service);
    CloseServiceHandle(manager);
    if (!read) return false;
    switch (status.dwCurrentState) {
        case SERVICE_RUNNING: std::puts("service: running"); return true;
        case SERVICE_STOPPED: std::puts("service: stopped"); break;
        case SERVICE_START_PENDING: std::puts("service: starting"); break;
        case SERVICE_STOP_PENDING: std::puts("service: stopping"); break;
        case SERVICE_PAUSED: std::puts("service: paused"); break;
        default: std::puts("service: transitional state"); break;
    }
    return false;
}

bool FindBootDevice(bool* known)
{
    constexpr ULONG flags = CM_GETIDLIST_FILTER_ENUMERATOR | CM_GETIDLIST_FILTER_PRESENT;
    std::vector<wchar_t> list;
    for (unsigned attempt = 0; attempt < 3; ++attempt) {
        ULONG size = 0;
        if (CM_Get_Device_ID_List_SizeW(&size, L"USB", flags) != CR_SUCCESS || !size) return false;
        list.resize(size);
        const CONFIGRET status = CM_Get_Device_ID_ListW(L"USB", list.data(), size, flags);
        if (status == CR_BUFFER_SMALL) continue;
        if (status != CR_SUCCESS) return false;
        *known = true;
        for (const wchar_t* id = list.data(); *id; id += wcslen(id) + 1)
            if (_wcsnicmp(id, L"USB\\VID_05A9&PID_0580\\", 22) == 0) return true;
        break;
    }
    return false;
}

const char* UsbSpeed(DEVINST camera)
{
    DEVINST hub = 0, composite = 0;
    ULONG port = 0, bytes = sizeof(port);
    DEVPROPTYPE type = 0;
    wchar_t hubId[MAX_DEVICE_ID_LEN] = {};
    if (CM_Get_Parent(&composite, camera, 0) != CR_SUCCESS || CM_Get_Parent(&hub, composite, 0) != CR_SUCCESS ||
        CM_Get_DevNode_PropertyW(composite, &DEVPKEY_Device_Address, &type, reinterpret_cast<PBYTE>(&port), &bytes, 0) !=
            CR_SUCCESS || type != DEVPROP_TYPE_UINT32 || !port ||
        CM_Get_Device_IDW(hub, hubId, MAX_DEVICE_ID_LEN, 0) != CR_SUCCESS)
        return nullptr;
    ULONG length = 0;
    GUID hubClass = GUID_DEVINTERFACE_USB_HUB;
    if (CM_Get_Device_Interface_List_SizeW(&length, &hubClass, hubId, CM_GET_DEVICE_INTERFACE_LIST_PRESENT) !=
            CR_SUCCESS || length < 2)
        return nullptr;
    std::vector<wchar_t> link(length);
    if (CM_Get_Device_Interface_ListW(&hubClass, hubId, link.data(), length, CM_GET_DEVICE_INTERFACE_LIST_PRESENT) !=
        CR_SUCCESS)
        return nullptr;

    const HANDLE handle = CreateFileW(link.data(), 0, FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr, OPEN_EXISTING, 0, nullptr);
    if (handle == INVALID_HANDLE_VALUE) return nullptr;
    USB_NODE_CONNECTION_INFORMATION_EX_V2 high = {};
    high.ConnectionIndex = port;
    high.Length = sizeof(high);
    high.SupportedUsbProtocols.Usb300 = 1;
    DWORD transferred = 0, transferredV2 = 0;
    const BOOL v2 = DeviceIoControl(handle, IOCTL_USB_GET_NODE_CONNECTION_INFORMATION_EX_V2,
        &high, sizeof(high), &high, sizeof(high), &transferredV2, nullptr);
    constexpr size_t pipeCount = 32;
    // The Windows structure ends with a variable-length pipe list.
    using Connection = USB_NODE_CONNECTION_INFORMATION_EX;
    alignas(Connection) BYTE buffer[sizeof(Connection) + pipeCount * sizeof(USB_PIPE_INFO)] = {};
    auto* connection = reinterpret_cast<Connection*>(buffer);
    connection->ConnectionIndex = port;
    const BOOL ex = DeviceIoControl(handle, IOCTL_USB_GET_NODE_CONNECTION_INFORMATION_EX, buffer,
        sizeof(buffer), buffer, sizeof(buffer), &transferred, nullptr);
    CloseHandle(handle);
    if (v2 && transferredV2 >= sizeof(high)) {
        if (high.Flags.DeviceIsOperatingAtSuperSpeedPlusOrHigher) return "SuperSpeedPlus (USB 3.x)";
        if (high.Flags.DeviceIsOperatingAtSuperSpeedOrHigher) return "SuperSpeed (USB 3.x)";
    }
    if (!ex || transferred < sizeof(Connection) || connection->ConnectionStatus != DeviceConnected) return nullptr;
    switch (connection->Speed) {
        case UsbSuperSpeed: return "SuperSpeed (USB 3.x)";
        case UsbHighSpeed: return "High-Speed (USB 2.0)";
        case UsbFullSpeed: return "Full-Speed";
        case UsbLowSpeed: return "Low-Speed";
        default: return nullptr;
    }
}

struct DeviceReport {
    bool video = false;
    bool issue = false;
};

DeviceReport ReportDevice()
{
    const auto usb = ps5cam::FindCameraUsbPath();
    const auto instance = ps5cam::FindPhysicalCameraInstance();
    const bool video = !ps5cam::FindPhysicalCameraLink().empty();
    if (!usb.found && instance.empty()) {
        bool known = false;
        if (FindBootDevice(&known)) {
            std::puts("camera device: detected in firmware boot mode, with no video endpoint");
            std::puts("camera hint: check that the service is running and the firmware is installed");
        } else std::puts(known ? "camera device: not detected" : "camera device: USB enumeration unavailable");
        return {false, true};
    }
    std::puts(video ? "camera device: video interface detected" : "camera device: connected with no video interface");
    DEVINST dev = 0;
    ULONG nodeStatus = 0, problem = 0;
    bool problemFound = false;
    const char* speed = nullptr;
    if (!instance.empty() && CM_Locate_DevNodeW(&dev, const_cast<wchar_t*>(instance.c_str()), CM_LOCATE_DEVNODE_NORMAL) ==
        CR_SUCCESS) {
        if (CM_Get_DevNode_Status(&nodeStatus, &problem, dev, 0) == CR_SUCCESS && problem) {
            std::printf("camera device problem: Windows code %lu\n", problem);
            problemFound = true;
        }
        speed = UsbSpeed(dev);
    }
    std::printf("USB link: %s\n", speed ? speed : "speed unavailable");
    if (speed && (*speed == 'H' || *speed == 'F' || *speed == 'L')) {
        std::puts("USB hint: the camera needs a SuperSpeed link for its full video modes; try a direct USB 3.x port and cable");
        problemFound = true;
    }
    if (usb.complete && usb.hubs.empty()) std::puts("USB topology: direct root port");
    else if (usb.complete || !usb.hubs.empty())
        std::printf("USB topology: %s%zu external hub(s), %u other device(s) on the camera's hub\n",
            usb.complete ? "" : "at least ", usb.hubs.size(), usb.neighbours);
    else std::puts("USB topology: unavailable");
    if (!usb.hubs.empty())
        std::puts("USB hint: shared hub bandwidth can prevent video delivery; a direct USB 3.x port can isolate this");
    if (video) {
        const bool mft = ps5cam::IsDeviceMftSet();
        const bool hidden = ps5cam::IsPhysicalCameraHidden();
        std::printf("physical camera visibility: %s\n", hidden ? "hidden from apps" : "visible");
        std::printf("device MFT: %s\n", mft ? "attached" : "not detected on all camera interfaces");
        const auto configuredMft = ps5cam::doctor::ReadConfiguredDeviceMft();
        if (configuredMft && *configuredMft != mft) {
            std::puts("camera issue: active device MFT attachment differs from the service setting");
            problemFound = true;
        }
    }
    return {video, problemFound || !video};
}

bool ReportSettings()
{
    DWORD fullHd = ps5cam::Settings{}.fullHdOnly, size = sizeof(fullHd);
    const LSTATUS status = RegGetValueW(HKEY_LOCAL_MACHINE, ps5cam::kRegRoot, L"FullHdOnly",
        RRF_RT_REG_DWORD | RRF_SUBKEY_WOW6464KEY, nullptr, &fullHd, &size);
    const bool defaults = status == ERROR_FILE_NOT_FOUND || status == ERROR_PATH_NOT_FOUND;
    if (status != ERROR_SUCCESS && !defaults) {
        std::printf("fullhdonly: unavailable (error %ld)\n", status);
        return false;
    }
    std::printf("fullhdonly: %u%s (%s)\n", fullHd != 0 ? 1u : 0u, defaults ? " (default)" : "",
        fullHd ? "only 1920x1080 at 60 fps offered by the PS5 processing endpoint" : "720p and 30 fps also offered");
    std::puts("formats are negotiated when apps open the camera; use dshow-rate 60 to test DirectShow negotiation");
    return true;
}

int CaptureWithDeadline(const std::wstring& module)
{
    // Media Foundation can block inside a driver even after a read times out, including at shutdown.
    // Keep that work in a short-lived process so the caller still gets an overall deadline.
    std::fflush(stdout);
    STARTUPINFOW startup = {};
    startup.cb = sizeof(startup);
    PROCESS_INFORMATION process = {};
    wchar_t args[] = L"ps5cam-ctl --doctor-capture-worker";
    if (module.empty() || !CreateProcessW(module.c_str(), args, nullptr, nullptr, TRUE, 0, nullptr, nullptr,
            &startup, &process)) {
        std::printf("capture: could not start diagnostics worker (error %lu)\n", GetLastError());
        return kCaptureIssue;
    }
    CloseHandle(process.hThread);
    const DWORD wait = WaitForSingleObject(process.hProcess, 10'000);
    DWORD code = kCaptureIssue;
    if (wait == WAIT_OBJECT_0 && GetExitCodeProcess(process.hProcess, &code)) {
        if (code != 0 && code != kCaptureIssue && code != 4) {
            std::printf("capture: diagnostics worker stopped unexpectedly (0x%08lX)\n", code);
            code = kCaptureIssue;
        }
    } else {
        TerminateProcess(process.hProcess, kCaptureIssue);
        if (wait == WAIT_TIMEOUT) {
            std::puts("capture: exceeded the 10-second limit");
            std::puts("capture hint: check USB connection and bandwidth, or close other apps using the PS5 Camera");
        } else std::puts("capture: could not collect diagnostics worker status");
        code = kCaptureIssue;
    }
    CloseHandle(process.hProcess);
    return static_cast<int>(code);
}

}  // namespace

std::optional<bool> ps5cam::doctor::ReadConfiguredDeviceMft()
{
    DWORD configuredMft = 0, size = sizeof(configuredMft);
    const LSTATUS status = RegGetValueW(HKEY_LOCAL_MACHINE, ps5cam::kRegServiceKey, L"UseDeviceMft",
        RRF_RT_REG_DWORD | RRF_SUBKEY_WOW6464KEY, nullptr, &configuredMft, &size);
    if (status != ERROR_SUCCESS) return std::nullopt;
    return configuredMft != 0;
}

int RunDoctor(int argc, wchar_t** argv)
{
    using ps5cam::doctor::Arguments;
    const auto args = ps5cam::doctor::ParseArguments(argc, argv);
    if (args == Arguments::Help || args == Arguments::Invalid) {
        FILE* output = args == Arguments::Help ? stdout : stderr;
        std::fputs("usage: ps5cam-ctl doctor [--no-capture]\n"
                   "Reports installed components, the camera and USB, and a short live sample.\n"
                   "--no-capture skips opening the camera.\n"
                   "Exit codes: 0 completed, 1 invalid argument, 2 installation or device issue,\n"
                   "            3 capture error or timeout, 4 mostly near-black frames.\n", output);
        return args == Arguments::Help ? 0 : 1;
    }
    std::puts("PS5 Camera diagnostics");
    const auto module = ModulePath();
    const bool versionIssue = ReportVersions(module);
    const bool serviceOk = ReportService();
    const bool settingsOk = ReportSettings();
    const auto device = ReportDevice();
    const int inventory = versionIssue || !serviceOk || !settingsOk || device.issue ? kInventoryIssue : 0;
    if (args == Arguments::NoCapture) {
        std::puts("capture: skipped (--no-capture)");
        return inventory;
    }
    if (!device.video) {
        std::puts("capture: skipped (PS5 Camera video interface unavailable)");
        return kInventoryIssue;
    }
    const int capture = CaptureWithDeadline(module);
    return capture ? capture : inventory;
}
