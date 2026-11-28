//
// Created by alexandr_eblan on 26.11.2026.
//
#pragma once
#include <iostream>
#include <vector>
#include <windows.h>
#include <string>
#ifndef BROOTFORCE_BROOTWITHBASE_H
#define BROOTFORCE_BROOTWITHBASE_H
//int tryBrootWithBase(std::vector<std::string>& basePass);
int tryBrootWithBase(const std::string& pass);
void TypeTextToWindow(HWND hWnd, const std::string& text);
#endif //BROOTFORCE_BROOTWITHBASE_H
