#pragma once

#include "V8Tree/Instance.h"

#include <atomic>

namespace RBX
{
    class DataModel;

    enum XboxKeyBoardType;
}


class KeyboardProvider
{
public:
    void registerTextBoxListener(RBX::DataModel* dm);
    static bool isActive() { return keyboardOn != 0; }
    void showKeyBoard(shared_ptr<RBX::Instance> instance);
    static void release() { keyboardOn = 0; }
    void showKeyBoard(std::string& title, std::string& description, const std::string& defaultText, RBX::XboxKeyBoardType keyboardType, std::function<void(Platform::String^)>& successLambda, std::function<void(void)>& cancelLambda);
    void showKeyBoardLua(std::string& title, std::string& description, std::string& defaultText, RBX::XboxKeyBoardType keyboardType, RBX::DataModel* dm);
private:

    rbx::signals::scoped_connection showKeyboardSignal;

    static volatile long keyboardOn;
};