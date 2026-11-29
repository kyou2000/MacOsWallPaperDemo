#pragma once
#include <stdio.h>

struct ScreenInfo{
    float logicalWidth;
    float logicalHeight;
    float physicalWidth;
    float physicalHeight;
    float scaleFactor;
    unsigned int displayID;
    bool isMainWindow;
};

void GetScreenInfo(ScreenInfo *screenInfos, int *nums);

static inline void ListScreenInfo(ScreenInfo *screenInfos, int nums){
    printf("screen count = %d\n", nums);
    for (int i = 0; i < nums; i++){
        const ScreenInfo info = screenInfos[i];
        printf("==========================\n");
        printf("logicalWidth = %f\n", info.logicalWidth);
        printf("logicalHeight = %f\n", info.logicalHeight);
        printf("physicalWidth = %f\n", info.physicalWidth);
        printf("physicalHeight = %f\n", info.physicalHeight);
        printf("scaleFactor = %f\n", info.scaleFactor);
        printf("displayID = %u\n", info.displayID);
        printf("isMainWindow = %d\n", info.isMainWindow);
        printf("==========================\n");
    }
    
}
