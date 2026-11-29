#pragma once
#include <string>

namespace UI{
    class Config{
        public:
            Config();
            ~Config() = default;

            int writeBack(const std::string& filePath);
            std::string getFilePath();
            bool isFirst();

        private:
            std::string getUsrRoot();
            bool createConfigFile();

        private:
            std::string cfgPath;
    };
}
