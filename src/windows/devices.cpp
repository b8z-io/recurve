#include "devices.h"

#include "com.h"

#include <initguid.h>
#include <mmdeviceapi.h>
#include <propkeydef.h>
#include <propsys.h>

// After what defines its macros.
#include <functiondiscoverykeys_devpkey.h>

namespace {

QString idOf(IMMDevice *device) {
    LPWSTR id = nullptr;
    if (FAILED(device->GetId(&id)))
        return {};
    const QString text = QString::fromWCharArray(id);
    CoTaskMemFree(id);
    return text;
}

QVariantList endpoints(IMMDeviceEnumerator *enumerator, EDataFlow flow) {
    QVariantList list;
    ComPtr<IMMDeviceCollection> devices;
    UINT count = 0;
    if (FAILED(enumerator->EnumAudioEndpoints(flow, DEVICE_STATE_ACTIVE, &devices)) || FAILED(devices->GetCount(&count)))
        return list;
    for (UINT i = 0; i < count; ++i) {
        ComPtr<IMMDevice> device;
        ComPtr<IPropertyStore> properties;
        if (FAILED(devices->Item(i, &device)))
            continue;
        const QString id = idOf(device.Get());
        QString name;
        PROPVARIANT value;
        PropVariantInit(&value);
        if (SUCCEEDED(device->OpenPropertyStore(STGM_READ, &properties))
            && SUCCEEDED(properties->GetValue(PKEY_Device_FriendlyName, &value)) && value.vt == VT_LPWSTR)
            name = QString::fromWCharArray(value.pwszVal);
        PropVariantClear(&value);
        if (!id.isEmpty())
            list.append(QVariantMap{{"name", id}, {"description", name.isEmpty() ? id : name}});
    }
    return list;
}

} // namespace

AudioDevices audioDevices() {
    const ComScope com;
    ComPtr<IMMDeviceEnumerator> enumerator;
    if (FAILED(CoCreateInstance(__uuidof(MMDeviceEnumerator), nullptr, CLSCTX_ALL, IID_PPV_ARGS(&enumerator))))
        return {};
    AudioDevices found{endpoints(enumerator.Get(), eRender), endpoints(enumerator.Get(), eCapture), {}};
    ComPtr<IMMDevice> current;
    if (SUCCEEDED(enumerator->GetDefaultAudioEndpoint(eRender, eConsole, &current)))
        found.current = idOf(current.Get());
    return found;
}
