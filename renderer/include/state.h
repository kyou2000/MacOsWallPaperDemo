#pragma once 

namespace State{ 
    enum class StateCode;

    static inline StateCode states;

    enum class StateCode : int{
        RUNNING = 0,
        STOP,
        Exit
    };

    void setStateRunning(){
        states = StateCode::RUNNING;
    }

    void setStateSTOP(){
        states = StateCode::STOP;
    }

    void setStateExit(){
        states = StateCode::Exit;
    }

    const StateCode getState() {
        return states;
    }
}