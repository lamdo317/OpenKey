//
//  SmartSwitchKey.cpp
//  OpenKey
//
//  Created by Tuyen on 8/13/19.
//  Copyright © 2019 Tuyen Mai. All rights reserved.
//

#include "SmartSwitchKey.h"
#include <map>
#include <iostream>
#include <memory.h>

//main data, i use `map` because it has O(Log(n))
static map<string, Int8> _smartSwitchKeyData;
static string _cacheKey = ""; //use cache for faster
static Int8 _cacheData = 0; //use cache for faster

// The saved format stores each identifier's length in one byte and the record count in two.
static const size_t MAX_ID_BYTES = 255;
static const size_t MAX_RECORDS = 65535;

// Only identifiers that fit the saved format are remembered; others last until the next app switch.
static bool canRemember(const string& bundleId) {
    if (bundleId.size() > MAX_ID_BYTES) return false;
    return _smartSwitchKeyData.count(bundleId) != 0 || _smartSwitchKeyData.size() < MAX_RECORDS;
}

void initSmartSwitchKey(const Byte* pData, const int& size) {
    _smartSwitchKeyData.clear();
    _cacheKey.clear();
    _cacheData = 0;
    if (!pData || size < 2) return;
    Uint16 count = 0;
    memcpy(&count, pData, 2);
    int cursor = 2;
    Uint8 bundleIdSize;
    Uint8 value;
    for (int i = 0; i < count; i++) {
        if (cursor >= size) return;
        bundleIdSize = pData[cursor++];
        if (bundleIdSize > size - cursor) return;
        string bundleId((char*)pData + cursor, bundleIdSize);
        cursor += bundleIdSize;
        if (cursor >= size) return;
        value = pData[cursor++];
        _smartSwitchKeyData[bundleId] = value;
    }
}

void getSmartSwitchKeySaveData(vector<Byte>& outData) {
    outData.assign(2, 0);
    Uint16 count = 0;
    for (std::map<string, Int8>::iterator it = _smartSwitchKeyData.begin(); it != _smartSwitchKeyData.end(); ++it) {
        if (it->first.length() > MAX_ID_BYTES || count == MAX_RECORDS) continue;
        outData.push_back((Byte)it->first.length());
        outData.insert(outData.end(), it->first.begin(), it->first.end());
        outData.push_back(it->second);
        count++;
    }
    outData[0] = (Byte)count;
    outData[1] = (Byte)(count>>8);
}

int getAppInputMethodStatus(const string& bundleId, const int& currentInputMethod) {
    if (_cacheKey.compare(bundleId) == 0) {
        return _cacheData;
    }
    if (_smartSwitchKeyData.find(bundleId) != _smartSwitchKeyData.end()) {
        _cacheKey = bundleId;
        _cacheData = _smartSwitchKeyData[bundleId];
        return _cacheData;
    }
    _cacheKey = bundleId;
    _cacheData = currentInputMethod;
    if (canRemember(bundleId))
        _smartSwitchKeyData[bundleId] = _cacheData;
    return -1;
}

void setAppInputMethodStatus(const string& bundleId, const int& language) {
    if (canRemember(bundleId))
        _smartSwitchKeyData[bundleId] = language;
    _cacheKey = bundleId;
    _cacheData = language;
}
