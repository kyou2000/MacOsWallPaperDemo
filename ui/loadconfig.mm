#include "loadconfig.h"
#include "../3rdparty/json.hpp"
#import <Foundation/Foundation.h>
#include <filesystem>
#include <pwd.h>
#include <fstream>
#include <iostream>

namespace UI{
    static inline int loadJsonFile(std::string& out, const std::string& cfgPath){
        std::ifstream file(cfgPath, std::ios::binary | std::ios::ate);
        if (!file) {
            return -1;
        }

        std::streamsize size = file.tellg();
        if (size <= 0) {
            return -1;
        }
        file.seekg(0, std::ios::beg);

        out.resize(size);
        file.read(out.data(), size); 
        if (!file) {
            return -1;
        }
        return 0;
    }

    Config::Config(){
        createConfigFile();
    }

    std::string Config::getFilePath(){
        std::string data;
        loadJsonFile(data, cfgPath);
        nlohmann::json json = nlohmann::json::parse(data);
        if (json.contains("filePath")){
            return json["filePath"].get<std::string>();
        }
        return {};
    }

    bool Config::isFirst(){
        std::string data;
        loadJsonFile(data, cfgPath);
        nlohmann::json json = nlohmann::json::parse(data);
        if (json.contains("isFirst")){
            return json["isFirst"].get<bool>();
        }
        return false;
    }

    int Config::writeBack(const std::string& filePath){
        nlohmann::json json = {
            { "filePath", filePath },
            { "isFirst", false }
        };

        std::string jsonStr = json.dump();

        std::ofstream ofs(cfgPath);
        if (!ofs){
            return -1;
        }

        ofs.write(jsonStr.c_str(), jsonStr.size());
        if (!ofs){
            return -1;
        }
        return 0;
    }

    std::string Config::getUsrRoot(){
        const char *xdg = getenv("XDG_CONFIG_HOME");
        if (xdg && xdg[0] == '/') {
            return std::string(xdg);
        }

        struct passwd *pwd = getpwuid(getuid());
        if (!pwd || !pwd->pw_dir) {
            return {};
        }
        return std::string(pwd->pw_dir);
    }

    bool Config::createConfigFile(){
        std::string cfgLibrary = getUsrRoot() + "/.wallpaper";
        cfgPath = cfgLibrary + "/wallpaper_cfg.json";

        // 先判断文件存不存在
        if (std::filesystem::exists(cfgPath)) return true;

        NSFileManager *fm = [NSFileManager defaultManager];
        NSString *nsPath = [NSString stringWithUTF8String:cfgLibrary.c_str()];
        NSError *error = nil;
        BOOL ok = [fm createDirectoryAtPath:nsPath
                withIntermediateDirectories:YES
                attributes:nil
                error:&error];

        if (!ok || error){
            return false;
        }

        nlohmann::json json = {
            { "filePath", "" },
            { "isFirst", true }
        };

        std::string jsonStr = json.dump();

        std::ofstream ofs(cfgPath);
        if (!ofs){
            return false;
        }

        ofs.write(jsonStr.c_str(), jsonStr.size());
        if (!ofs){
            return false;
        }
        return true;
    }
}