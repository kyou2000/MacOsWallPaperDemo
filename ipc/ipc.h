#pragma once
#include <string>
#include <thread>
#include <stddef.h>
#include <semaphore.h>
#include <atomic>

namespace Ipc{
    // 回调函数处理
    typedef void (*IpcMessageCallback)(void *userData);

    class IPC{
        public:
            IPC(bool isPara);
            ~IPC();
            bool isValid() const;
            IPC& operator=(const IPC&) = delete;

            void sendMsg();
            void *getSendBuffer();
            void *getRecvBuffer();
            void startListening(void *userData, IpcMessageCallback func);
            void clean();

        private:
            sem_t *semSend = SEM_FAILED;
            sem_t *semRecv = SEM_FAILED;
            int fd = -1;
            void *dataW = nullptr;
            void *dataR = nullptr;
            bool mapped = false;
            std::thread recvThread;
            bool isParent;
            std::atomic<bool> isRunning {false};
    };
}
