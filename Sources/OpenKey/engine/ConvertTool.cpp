//
//  ConvertTool.cpp
//  OpenKey
//
//  Created by Tuyen on 9/4/19.
//  Copyright © 2019 Tuyen Mai. All rights reserved.
//
#include <locale>
#include <codecvt>
#include "ConvertTool.h"
#include "Engine.h"
#include <iostream>
#include <memory.h>

//option
bool convertToolDontAlertWhenCompleted = false;
bool convertToolToAllCaps = false;
bool convertToolToAllNonCaps = false;
bool convertToolToCapsFirstLetter = false;
bool convertToolToCapsEachWord = false;
bool convertToolRemoveMark = false;
Uint8 convertToolFromCode = 0;
Uint8 convertToolToCode = 0;
int convertToolHotKey = 0;

static vector<Uint8> _breakCode = {'.', '?', '!'};

static bool findKeyCode(const Uint32& charCode, const Uint8& code, int& j, int& k) {
    //find character which has tone/mark
    for (map<Uint32, vector<Uint16>>::iterator it = _codeTable[code].begin(); it != _codeTable[code].end(); ++it) {
        for (int z = 0; z < it->second.size(); z++) {
            if (charCode == it->second[z]) {
                j = it->first;
                k = z;
                return true;
            }//end if
        }
    }
    return false;
}

static Uint16 getUnicodeCompoundMarkIndex(const Uint16& mark) {
    for (int i = 0; i < 5; i++) {
        if (mark == _unicodeCompoundMark[i]) {
            return ((i + 1) << 13);
        }
    }
    return 0;
}

string convertUtil(const string& sourceString) {
    wstring data = utf8ToWideString(sourceString);
    Uint16 t = 0, target;
    int j, k;
    vector<wchar_t> _temp;
    bool hasBreak = false;
    const bool autoCase = convertToolToCapsFirstLetter || convertToolToCapsEachWord;
    bool shouldUpperCase = autoCase;
    for (size_t i = 0; i < data.size(); ++i) {
        const bool upper = convertToolToAllCaps || shouldUpperCase;
        const bool lower = convertToolToAllNonCaps || (autoCase && !shouldUpperCase);
        t = (Uint16)data[i];
        bool matched = false;
        if (i + 1 < data.size()) {
            Uint16 pair = 0;
            if (convertToolFromCode == 2 || convertToolFromCode == 4)
                pair = t | (data[i + 1] << 8);
            else if (convertToolFromCode == 3) {
                const Uint16 mark = getUnicodeCompoundMarkIndex(data[i + 1]);
                if (mark) pair = t | mark;
            }
            if (pair && findKeyCode(pair, convertToolFromCode, j, k)) {
                matched = true;
                ++i;
            }
        }

        if (matched || findKeyCode(t, convertToolFromCode, j, k)) {
            // Each encoding stores uppercase and lowercase as adjacent pairs.
            if (upper) k &= ~1;
            else if (lower) k |= 1;
            target = _codeTable[convertToolToCode][j][k];
            if (convertToolRemoveMark) {
                target = keyCodeToCharacter((Uint8)j);
                _temp.push_back(k % 2 ? towlower(target) : towupper(target));
            } else if ((convertToolToCode == 2 || convertToolToCode == 4) && HIBYTE(target) > 32) {
                _temp.push_back((Uint8)target);
                _temp.push_back(target >> 8);
            } else if (convertToolToCode == 3 && (target >> 13)) {
                _temp.push_back(target & 0x1FFF);
                _temp.push_back(_unicodeCompoundMark[(target >> 13) - 1]);
            } else {
                _temp.push_back(target);
            }
            shouldUpperCase = false;
            hasBreak = false;
            continue;
        }

        //if dont find => normal char
        if (upper)
            _temp.push_back(towupper(data[i]));
        else if (lower)
            _temp.push_back(towlower(data[i]));
        else
            _temp.push_back(data[i]);
        
        if (t == '\n' || (hasBreak && t == ' ')) {
            if (convertToolToCapsFirstLetter || convertToolToCapsEachWord)
                shouldUpperCase = true;
        } else if (t == ' ' && convertToolToCapsEachWord) {
            shouldUpperCase = true;
        } else if (std::find(_breakCode.begin(), _breakCode.end(), t) != _breakCode.end()) {
            hasBreak = true;
        } else {
            shouldUpperCase = false;
            hasBreak = false;
        }
    }
    _temp.push_back(0);
    wstring str(_temp.begin(), _temp.end());
    return wideStringToUtf8(str);
}

