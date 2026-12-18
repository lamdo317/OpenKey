//
//  Macro.cpp
//  OpenKey
//
//  Created by Tuyen on 8/4/19.
//  Copyright © 2019 Tuyen Mai. All rights reserved.
//

#include "Macro.h"
#include "Vietnamese.h"
#include "Engine.h"
#include <iostream>
#include <memory.h>
#include <fstream>
#include <stdexcept>

using namespace std;

//main data
map<vector<Uint32>, MacroData> macroMap;

extern int vCodeTable;
//local variable
static int c = 0;
static bool _macroFlag = false;
static Uint16 _kChar = 0;
static Uint32 _charBuff;
static int _kMacro;

static void convert(const string& str, vector<Uint32>& outData) {
    outData.clear();
    wstring data = utf8ToWideString(str);
    Uint32 t = 0;
    int kSign = -1;
    int k = 0;
    for (int i = 0; i < data.size(); i++) {
        t = (Uint32)data[i];
        
        //find normal character fist
        if (_characterMap.find(t) != _characterMap.end()) {
            outData.push_back(_characterMap[t]);
            continue;
        }
        
        //find character which has tone/mark
        for (map<Uint32, vector<Uint16>>::iterator it = _codeTable[0].begin(); it != _codeTable[0].end(); ++it) {
            kSign = -1;
            k = 0;
            for (int j = 0; j < it->second.size(); j++) {
                if ((Uint16)t == it->second[j]) {
                    kSign = 0;
                    outData.push_back(_codeTable[vCodeTable][it->first][k] | CHAR_CODE_MASK);
                    break;
                }//end if
                k++;
            }
            if (kSign != -1)
                break;
        }
        if (kSign != -1)
            continue;
        
        //find other character
        outData.push_back(t | PURE_CHARACTER_MASK); //mark it as pure character
    }
}

// Macros are typed into other applications, where a control character can act
// as a keystroke (a carriage return can submit a terminal command). Shortcuts
// allow none. Expansions allow tab and, unless they come from an import file,
// line breaks, which are stored as "\n". Cleans text in place; false if the
// text is empty, not valid UTF-8 or breaks these rules.
static bool cleanMacroText(string& text, bool isExpansion, bool allowLineBreaks) {
    if (text.empty() || text.find('\0') != string::npos) return false;
    wstring wide;
    try {
        wide = utf8ToWideString(text);
        if (wideStringToUtf8(wide) != text) return false;
    } catch (const std::range_error&) {
        return false;
    }
    wstring clean;
    clean.reserve(wide.size());
    for (size_t i = 0; i < wide.size(); i++) {
        const wchar_t ch = wide[i];
        if (ch == L'\r' || ch == L'\n') {
            if (!isExpansion || !allowLineBreaks) return false;
            if (ch == L'\r' && i + 1 < wide.size() && wide[i + 1] == L'\n') i++;
            clean.push_back(L'\n');
        } else if (ch == L'\t') {
            if (!isExpansion) return false;
            clean.push_back(ch);
        } else if (ch < 0x20 || (ch >= 0x7F && ch <= 0x9F)) { // C0, DEL and C1 controls
            return false;
        } else {
            clean.push_back(ch);
        }
    }
    text = wideStringToUtf8(clean);
    return true;
}

static bool insertMacro(map<vector<Uint32>, MacroData>& entries, bool overwrite, string macroText, string macroContent, bool allowLineBreaks);

/**
 * data structure:
 * byte 0 and 1: macro count
 *
 * byte n: macroText size (macroTextSize)
 * byte n + macroTextSize: macroText data
 *
 * byte m, m+1: macroContentSize
 * byte m+1 + macroContentSize: macroContent data
 *
 * ...
 * next macro
 */
void initMacroMap(const Byte* pData, const int& size) {
    macroMap.clear();
    if (!pData || size < 2) return;
    Uint16 macroCount = 0;
    memcpy(&macroCount, pData, 2);
    int cursor = 2;
    Uint8 macroTextSize;
    Uint16 macroContentSize;
    for (int i = 0; i < macroCount; i++) {
        if (cursor >= size) return;
        macroTextSize = pData[cursor++];
        if (macroTextSize > size - cursor) return;
        string macroText((char*)pData + cursor, macroTextSize);
        cursor += macroTextSize;
        
        if (size - cursor < 2) return;
        memcpy(&macroContentSize, pData + cursor, 2);
        cursor+=2;
        if (macroContentSize > size - cursor) return;
        string macroContent((char*)pData + cursor, macroContentSize);
        cursor += macroContentSize;

        // Saved settings can be changed by other programs: skip entries that break the macro rules.
        insertMacro(macroMap, true, macroText, macroContent, true);
    }
}

void getMacroSaveData(vector<Byte>& outData) {
    Uint16 totalMacro = (Uint16)macroMap.size();
    outData.push_back((Byte)totalMacro);
    outData.push_back((Byte)(totalMacro>>8));
    
    for (std::map<vector<Uint32>, MacroData>::iterator it = macroMap.begin(); it != macroMap.end(); ++it) {
        outData.push_back((Byte)it->second.macroText.size());
        for (int j = 0; j < it->second.macroText.size(); j++) {
            outData.push_back(it->second.macroText[j]);
        }
        
        Uint16 macroContentSize = (Uint16)it->second.macroContent.size();
        outData.push_back((Byte)macroContentSize);
        outData.push_back(macroContentSize>>8);
        for (int j = 0; j < macroContentSize; j++) {
            outData.push_back(it->second.macroContent[j]);
        }
    }
}

static bool modifyCaseUnicode(Uint32& code, const bool& isUpperCase=true) {
    _charBuff = code;
    if (!(code & CHAR_CODE_MASK)) { //for normal char
        code &= isUpperCase ? CAPS_MASK :  ~CAPS_MASK;
        return code != _charBuff;
    }
    
    //for unicode character
    for (map<Uint32, vector<Uint16>>::iterator it = _codeTable[vCodeTable].begin(); it != _codeTable[vCodeTable].end(); ++it) {
        for (_kMacro = 0; _kMacro < it->second.size(); _kMacro++) {
            if ((Uint16)code == it->second[_kMacro]) {
                if (_kMacro % 2 == 0 && !isUpperCase)
                    _kMacro++;
                else if (_kMacro % 2 != 0 && isUpperCase)
                    _kMacro--;
                code = _codeTable[vCodeTable][it->first][_kMacro] | CHAR_CODE_MASK;
                return code != _charBuff;;
            }//end if
        }
    }
    return false;
}

bool findMacro(vector<Uint32>& key, vector<Uint32>& macroContentCode) {
    for (c = 0; c < key.size(); c++) {
        key[c] = getCharacterCode(key[c]);
    }
    if (macroMap.find(key) != macroMap.end()) {
        macroContentCode.clear();
        MacroData data = macroMap[key];
        macroContentCode = data.macroContentCode;
        return true;
    }
    if (vAutoCapsMacro) {
        _macroFlag = false;
        if (key.size() > 1 && modifyCaseUnicode(key[1], false)) {
            _macroFlag = true;
            for (c = 2; c < key.size(); c++) {
                modifyCaseUnicode(key[c], false);
            }
        }
        
        if (key.size() > 0 && modifyCaseUnicode(key[0], false)) {
            if (macroMap.find(key) != macroMap.end()) {
                macroContentCode.clear();
                MacroData data = macroMap[key];
                macroContentCode = data.macroContentCode;
                for (c = 0; c < macroContentCode.size(); c++) {
                    if (c == 0 || _macroFlag) {
                        _kChar = keyCodeToCharacter(macroContentCode[c]);
                        if (_kChar != 0) {
                            _kChar = toupper(_kChar);
                            macroContentCode[c] = _characterMap[_kChar];
                            continue;
                        }
                        if (macroContentCode[c] & CHAR_CODE_MASK) {
                            modifyCaseUnicode(macroContentCode[c]);
                        }
                    }
                }
                return true;
            }
        }
    }
    return false;
}

bool hasMacro(const string& macroName) {
    vector<Uint32> key;
    convert(macroName, key);
    return (macroMap.find(key) != macroMap.end());
}

void getAllMacro(vector<vector<Uint32>>& keys, vector<string>& macroTexts, vector<string>& macroContents) {
    keys.clear();
    macroTexts.clear();
    macroContents.clear();
    for (std::map<vector<Uint32>, MacroData>::iterator it = macroMap.begin(); it != macroMap.end(); ++it) {
        keys.push_back(it->first);
        macroTexts.push_back(it->second.macroText);
        macroContents.push_back(it->second.macroContent);
    }
}

static bool insertMacro(map<vector<Uint32>, MacroData>& entries, bool overwrite, string macroText, string macroContent, bool allowLineBreaks) {
    if (!cleanMacroText(macroText, false, false) || !cleanMacroText(macroContent, true, allowLineBreaks))
        return false;
    // The saved format uses one byte for the shortcut length and two for its expansion.
    if (macroText.size() > 255 || macroContent.size() > 65535) return false;
    vector<Uint32> key;
    convert(macroText, key);
    if (entries.find(key) == entries.end()) { //add new macro
        if (entries.size() >= 65535) return false;
        MacroData data;
        data.macroText = macroText;
        data.macroContent = macroContent;
        convert(macroContent, data.macroContentCode);
        entries[key] = data;
    } else if (overwrite) { //edit this macro
        entries[key].macroContent = macroContent;
        convert(macroContent, entries[key].macroContentCode);
    }
    return true;
}

bool addMacro(const string& macroText, const string& macroContent) {
    return insertMacro(macroMap, true, macroText, macroContent, true);
}

bool deleteMacro(const string& macroText) {
    vector<Uint32> key;
    convert(macroText, key);
    if (macroMap.find(key) != macroMap.end()) {
        macroMap.erase(key);
        return true;
    }
    return false;
}

void onTableCodeChange() {
    for (std::map<vector<Uint32>, MacroData>::iterator it = macroMap.begin(); it != macroMap.end(); ++it) {
        convert(it->second.macroContent, it->second.macroContentCode);
    }
}

int saveToFile(const string& path) {
    try {
#ifdef _WIN32
        ofstream myfile(utf8ToWideString(path).c_str());
#else
        ofstream myfile(path.c_str());
#endif
        myfile << ";Compatible OpenKey Macro Data file for UniKey*** version=1 ***\n";
        int skipped = 0;
        for (std::map<vector<Uint32>, MacroData>::iterator it = macroMap.begin(); it != macroMap.end(); ++it) {
            // The file holds one macro per line, so a multi-line expansion cannot be written.
            if (it->second.macroContent.find('\n') != string::npos) {
                skipped++;
                continue;
            }
            myfile << it->second.macroText << ":" << it->second.macroContent << "\n";
        }
        myfile.close();
        return myfile ? skipped : -1;
    } catch (const std::range_error&) {
        return -1;
    }
}

bool readFromFile(const string& path, const bool& append) {
    try {
#ifdef _WIN32
        ifstream input(utf8ToWideString(path).c_str(), ios::binary);
#else
        ifstream input(path.c_str(), ios::binary);
#endif
        string line;
        if (!getline(input, line)) return false;
        if (line.compare(0, 3, "\xEF\xBB\xBF") == 0) line.erase(0, 3);
        // Both OpenKey and UniKey exports start with a comment identifying UniKey.
        if (line.empty() || line[0] != ';' || line.find("UniKey") == string::npos)
            return false;

        decltype(macroMap) pending;
        if (append) pending = macroMap;
        bool found = false;
        while (getline(input, line)) {
            if (!line.empty() && line.back() == '\r') line.pop_back();
            if (line.empty()) continue;
            // A shortcut may itself start with a colon.
            const size_t separator = line.find(':', 1);
            if (separator == string::npos || line.size() > 255 + 1 + 65535)
                return false;
            // The file has one macro per line, so a carriage return left inside a line is rejected.
            if (!insertMacro(pending, false, line.substr(0, separator), line.substr(separator + 1), false))
                return false;
            found = true;
        }
        if (!found || input.bad() || !input.eof()) return false;
        macroMap.swap(pending);
        return true;
    } catch (const std::range_error&) {
        return false;
    }
}
