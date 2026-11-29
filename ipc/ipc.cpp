#include "ipc.h"
#include <stdio.h>
#include <fcntl.h>
#include <sys/mman.h>
#include <unistd.h>
#include <cstdint>
#include <string.h>
#include <errno.h>

constexpr const char *semNameP = "TEAMID.com.myapp.app/mySemP";
constexpr const char *semNameC = "TEAMID.com.myapp.app/mySemC";
constexpr const char *shmName = "TEAMID.com.myapp.app/myShm";
constexpr size_t shm_size = 4096;

// 这里需要有标记来区分是主进程还是子进程，实际上会有一个主进程和多个子进程
// 父进程要创建所有的信号量，并且要求子进程必须在父进程创建完后再创建
namespace Ipc{
    IPC::IPC(bool isParent){
        this->isParent = isParent;
        if (isParent){
            semSend = sem_open(semNameP, O_CREAT, 0644, 0);
            if (semSend == SEM_FAILED){
                fprintf(stderr, "sem_open(%s) failed: errno=%d (%s)\n",
                        semNameP, errno, strerror(errno));
                return;
            }

            // 共享内存空间仅由父进程创建
            fd = shm_open(shmName, O_CREAT | O_RDWR, 0644);
            if (fd == -1){
                fprintf(stderr, "shm_open(%s) failed: errno=%d (%s)\n",
                        shmName, errno, strerror(errno));
                return;
            }
            // 设置共享内存大小
            if (ftruncate(fd, shm_size) == -1){
                fprintf(stderr, "ftruncate(fd=%d, size=%zu) failed: errno=%d (%s)\n",
            fd, shm_size, errno, strerror(errno));
            }

            dataW = mmap(nullptr, shm_size, PROT_READ | PROT_WRITE, MAP_SHARED, fd, 0);
            if (dataW == MAP_FAILED){
                fprintf(stderr, "parent mmap failed: errno=%d (%s)\n",
                        errno, strerror(errno));
                return;
            }
            mapped = true;
            dataR = (void *)((uint64_t)dataW + 2048);

            // 设置接收端的
            semRecv = sem_open(semNameC, O_CREAT, 0644, 0);
            if (semRecv == SEM_FAILED){
                fprintf(stderr, "sem_open(%s) failed: errno=%d (%s)\n",
                        semNameC, errno, strerror(errno));
                return;
            }

        } else {
            semSend = sem_open(semNameC, 0);
            if (semSend == SEM_FAILED){
                fprintf(stderr, "sem_open(%s) failed: errno=%d (%s)\n",
                        semNameC, errno, strerror(errno));
                return;
            }

            fd = shm_open(shmName, O_RDWR, 0);
            if (fd == -1){
                fprintf(stderr, "shm_open(%s) failed: errno=%d (%s)\n",
                        shmName, errno, strerror(errno));
                return;
            }

            dataR = mmap(nullptr, shm_size, PROT_READ | PROT_WRITE, MAP_SHARED, fd, 0);
            if (dataR == MAP_FAILED){
                fprintf(stderr, "child mmap failed: errno=%d (%s)\n",
                        errno, strerror(errno));
                return;
            }
            mapped = true;
            dataW = (void *)((uint64_t)dataR + 2048);

            semRecv = sem_open(semNameP, 0);
            if (semRecv == SEM_FAILED){
                fprintf(stderr, "sem_open(%s) failed: errno=%d (%s)\n",
                        semNameP, errno, strerror(errno));
                return;
            }
        }
    }

    void IPC::sendMsg(){
        sem_post(semSend);
    }

    void *IPC::getSendBuffer(){
        return dataW;
    }

    void *IPC::getRecvBuffer(){
        return dataR;
    }

    bool IPC::isValid() const {
        return semSend != SEM_FAILED && semRecv != SEM_FAILED &&
               fd != -1 && mapped;
    }

    // 接收信息需要开新线程异步接收，并进行更新状态机
    // 涉及信息处理函数，此处使用传入回调函数处理
    void IPC::startListening(void *userData, IpcMessageCallback func){
        if (!isValid()){
            fprintf(stderr, "startListening called with invalid IPC state\n");
            return;
        }
        isRunning.store(true);

        // 关于lambda表达式传参问题
        // 这里一定要用拷贝真实值到表达式内，不然离开这个函数参数失效，会触发段错误
        recvThread = std::thread([this, userData, func]{
            while (isRunning.load()){
                if (sem_wait(semRecv) == -1){
                    if (errno == EINTR) continue;
                    printf("other error !\n");
                    break;
                }
                func(userData);
            }
        });
    }

    // 清理函数
    void IPC::clean(){
        if (isRunning.exchange(false)){
            sem_post(semRecv);
            if (recvThread.joinable()){
                recvThread.join();
            }
        }

        if (semRecv != SEM_FAILED){
            sem_close(semRecv);
            semRecv = SEM_FAILED;
        }
        if (semSend != SEM_FAILED){
            sem_close(semSend);
            semSend = SEM_FAILED;
        }

        if (isParent){
            if (mapped){
                munmap(dataW, shm_size);
            }
            sem_unlink(semNameP);
            sem_unlink(semNameC);
            shm_unlink(shmName);
        } else {
            if (mapped){
                munmap(dataR, shm_size);
            }
        }

        if (fd != -1){
            close(fd);
            fd = -1;
        }
        mapped = false;
    }

    IPC::~IPC(){
        clean();
    }
}
