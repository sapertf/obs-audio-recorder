// SPDX-License-Identifier: GPL-3.0-or-later
#define NOMINMAX
#include <windows.h>
#include <shlobj.h>
#include <filesystem>
#include <string>
#include <fstream>
#include <vector>
#pragma comment(lib,"version.lib")
namespace fs=std::filesystem;
static constexpr auto title=L"obs-audio-recorder 6.0.0";
static bool quiet=false;
static int message(const wchar_t *s,int result=1){
    if(!quiet) MessageBoxW(nullptr,s,title,result?MB_ICONWARNING:MB_ICONINFORMATION);
    return result;
}
static fs::path folder(int id){
    wchar_t s[MAX_PATH]{};
    if(FAILED(SHGetFolderPathW(nullptr,id,nullptr,0,s))) throw 1;
    return s;
}
static bool compatible(const fs::path &root){
    auto bin=root/L"bin/64bit";
    for(auto f:{L"obs64.exe",L"avcodec-61.dll",L"avutil-59.dll",L"Qt6Widgets.dll"})
        if(!fs::is_regular_file(bin/f)) return false;
    auto exe=bin/L"obs64.exe";
    DWORD ignored=0;
    auto size=GetFileVersionInfoSizeW(exe.c_str(),&ignored);
    if(!size) return false;
    std::vector<char> data(size);
    VS_FIXEDFILEINFO *info=nullptr;
    UINT length=0;
    return GetFileVersionInfoW(exe.c_str(),0,size,data.data()) &&
        VerQueryValueW(data.data(),L"\\",reinterpret_cast<void**>(&info),&length) &&
        length>=sizeof(VS_FIXEDFILEINFO) && info->dwFileVersionMS==MAKELONG(1,31) &&
        HIWORD(info->dwFileVersionLS)==2;
}
static bool matches(const fs::path &path,const char*data,DWORD n){
    if(!fs::is_regular_file(path) || fs::file_size(path)!=n) return false;
    std::vector<char> check(n);
    std::ifstream in(path,std::ios::binary);
    return in.read(check.data(),n) && memcmp(check.data(),data,n)==0;
}
static int install(){
    bool portable=false;
    fs::path root=folder(CSIDL_PROGRAM_FILES)/L"obs-studio";
    for(int i=1;i<__argc;++i){
        std::wstring arg=__wargv[i];
        if(arg==L"--quiet") quiet=true;
        else if(arg==L"--portable" && i+1<__argc){root=fs::absolute(__wargv[++i]); portable=true;}
        else if(arg==L"--obs" && i+1<__argc) root=fs::absolute(__wargv[++i]);
        else return message(L"Usage: setup.exe [--obs PATH | --portable PATH] [--quiet]");
    }
    if(!compatible(root) || (portable && !fs::is_regular_file(root/L"portable_mode.txt")))
        return message(L"找不到相容的 OBS Studio。請使用 Windows x64 OBS 31.1.2。\nCustom path: --obs \"D:\\obs-studio\"",2);
    auto base=portable?root:folder(CSIDL_COMMON_APPDATA);
    auto dest=base;
    auto sub=portable?fs::path(L"obs-plugins/64bit"):fs::path(L"obs-studio/plugins/audio-take/bin/64bit");
    for(const auto &part:sub){
        dest/=part;
        fs::create_directory(dest);
        if(GetFileAttributesW(dest.c_str())&FILE_ATTRIBUTE_REPARSE_POINT)
            return message(L"安裝路徑含有連結，請改用手動安裝。",3);
    }
    if(!portable) fs::create_directory(dest.parent_path().parent_path()/L"data");
    auto file=dest/L"audio-take.dll";
    auto resource=FindResourceW(nullptr,MAKEINTRESOURCEW(101),RT_RCDATA);
    auto n=SizeofResource(nullptr,resource);
    auto data=static_cast<const char*>(LockResource(LoadResource(nullptr,resource)));
    if(!data || n<2 || data[0]!='M' || data[1]!='Z') return message(L"安裝檔損壞。",4);
    if(matches(file,data,n)) return message(L"此版本已安裝。請重新啟動 OBS。",0);
    std::wstring suffix=L"."+std::to_wstring(GetCurrentProcessId())+L"."+std::to_wstring(GetTickCount64());
    auto temp=dest/(L"audio-take"+suffix+L".tmp");
    auto backup=dest/(L"audio-take"+suffix+L".bak");
    HANDLE h=CreateFileW(temp.c_str(),GENERIC_WRITE,0,nullptr,CREATE_NEW,FILE_ATTRIBUTE_NORMAL,nullptr);
    if(h==INVALID_HANDLE_VALUE) return message(L"無法寫入外掛目錄，請檢查權限。",5);
    DWORD written=0;
    bool ok=WriteFile(h,data,n,&written,nullptr) && written==n && FlushFileBuffers(h);
    CloseHandle(h);
    if(ok && matches(temp,data,n)){
        if(fs::exists(file)){
            auto attr=GetFileAttributesW(file.c_str());
            if(!(attr&(FILE_ATTRIBUTE_DIRECTORY|FILE_ATTRIBUTE_REPARSE_POINT)) &&
               CopyFileW(file.c_str(),backup.c_str(),TRUE))
                ok=MoveFileExW(temp.c_str(),file.c_str(),MOVEFILE_REPLACE_EXISTING|MOVEFILE_WRITE_THROUGH)!=0;
            else ok=false;
        }else ok=MoveFileExW(temp.c_str(),file.c_str(),MOVEFILE_WRITE_THROUGH)!=0;
    }else ok=false;
    if(!ok){
        DeleteFileW(temp.c_str());
        return message(L"無法更新。請關閉 OBS 並確認外掛目錄可寫入，再試一次。",6);
    }
    if(!matches(file,data,n)){
        if(fs::is_regular_file(backup) && MoveFileExW(backup.c_str(),file.c_str(),MOVEFILE_REPLACE_EXISTING|MOVEFILE_WRITE_THROUGH))
            return message(L"安裝驗證失敗，已還原舊版。",7);
        return message(L"安裝驗證失敗，請檢查外掛目錄。",7);
    }
    return message(L"安裝完成。請重新啟動 OBS，在「開始錄製」下方按「開始錄音」。\nInstalled. Restart OBS to use the audio recorder.",0);
}
int WINAPI wWinMain(HINSTANCE,HINSTANCE,PWSTR,int){
    try{return install();}catch(...){return message(L"無法安裝，請確認 OBS 路徑及寫入權限。",8);}
}
