//
// Created by alexandr_eblan on 28.11.2026.
//
#pragma once

#include <windows.h>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <fstream>
#include <iostream>
#include <limits>
#include <string>

#ifndef BROOTFORCE_BROOTMDBFILE_H
#define BROOTFORCE_BROOTMDBFILE_H
bool GetJet4DatabasePassword(const std::string& filePath, std::wstring& password, std::string& error);
#endif //BROOTFORCE_BROOTMDBFILE_H
