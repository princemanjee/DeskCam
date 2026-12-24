// Asks the owner whether another machine may send its picture.
#pragma once
#include <windows.h>

#include <atomic>
#include <functional>
#include <string>
#include <thread>

namespace deskcam {

// A small window on its own thread, so the tray goes on working. It stays above other windows but does
// not take the keyboard, so nobody allows a machine by typing. Refuse is the default.
class Question {
public:
    // `answered` is called on that thread, unless the question is taken back first.
    Question(std::wstring title, std::wstring machine, std::function<void(bool allow)> answered);
    ~Question(); // Takes the question back.

private:
    static HRESULT CALLBACK Event(HWND window, UINT message, WPARAM wp, LPARAM lp, LONG_PTR self);
    void Show();

    const std::wstring title_, machine_;
    const std::function<void(bool)> answered_;
    std::atomic<bool> takenBack_ = false;
    std::thread thread_;
};

}
