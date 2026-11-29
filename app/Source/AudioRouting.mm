#include "AudioRouting.h"

#import <AVFoundation/AVFoundation.h>
#import <objc/runtime.h>

namespace routing
{
    static std::string toStd (NSString* s) { return s != nil ? std::string ([s UTF8String]) : std::string(); }

    static bool isExternal (AVAudioSessionPort type)
    {
        return [type isEqualToString: AVAudioSessionPortUSBAudio]
            || [type isEqualToString: AVAudioSessionPortLineIn]
            || [type isEqualToString: AVAudioSessionPortHeadsetMic]
            || [type isEqualToString: AVAudioSessionPortThunderbolt]
            || [type isEqualToString: AVAudioSessionPortPCI]
            || [type isEqualToString: AVAudioSessionPortFireWire];
    }

    static bool isWireless (AVAudioSessionPort type)
    {
        return [type isEqualToString: AVAudioSessionPortCarAudio]
            || [type isEqualToString: AVAudioSessionPortBluetoothA2DP]
            || [type isEqualToString: AVAudioSessionPortBluetoothHFP]
            || [type isEqualToString: AVAudioSessionPortBluetoothLE]
            || [type isEqualToString: AVAudioSessionPortAirPlay];
    }

    bool outputIsWireless()
    {
        for (AVAudioSessionPortDescription* port in [AVAudioSession sharedInstance].currentRoute.outputs)
            if (isWireless (port.portType))
                return true;
        return false;
    }

    bool interfaceConnected()
    {
        auto* session = [AVAudioSession sharedInstance];
        for (AVAudioSessionPortDescription* port in session.availableInputs)
            if (isExternal (port.portType))
                return true;
        for (AVAudioSessionPortDescription* port in session.currentRoute.outputs)     // playing only, there are no inputs to see
            if (isExternal (port.portType))
                return true;
        return false;
    }

    std::vector<Input> availableInputs()
    {
        std::vector<Input> result;
        auto* session = [AVAudioSession sharedInstance];
        NSArray<AVAudioSessionPortDescription*>* current = session.currentRoute.inputs;

        for (AVAudioSessionPortDescription* port in session.availableInputs)
        {
            Input in;
            in.id = toStd (port.UID);
            in.name = toStd (port.portName);
            in.builtIn = [port.portType isEqualToString: AVAudioSessionPortBuiltInMic];
            in.external = isExternal (port.portType);

            for (AVAudioSessionPortDescription* active in current)
            {
                if ([active.UID isEqualToString: port.UID])
                {
                    in.selected = true;
                    in.channels = (int) active.channels.count;
                }
            }

            if (in.channels == 0)
                in.channels = (int) port.channels.count;

            result.push_back (in);
        }

        return result;
    }

    std::string selectInput (const std::string& id)
    {
        auto* session = [AVAudioSession sharedInstance];
        NSString* wanted = [NSString stringWithUTF8String: id.c_str()];

        for (AVAudioSessionPortDescription* port in session.availableInputs)
        {
            if ([port.UID isEqualToString: wanted])
            {
                NSError* error = nil;
                if (! [session setPreferredInput: port error: &error])
                    return error != nil ? toStd (error.localizedDescription) : std::string ("iOS refused the input");
                return {};
            }
        }

        return "That input is no longer available";
    }

    std::string describeRoute()
    {
        auto* route = [AVAudioSession sharedInstance].currentRoute;
        auto names = [] (NSArray<AVAudioSessionPortDescription*>* ports)
        {
            std::string s;
            for (AVAudioSessionPortDescription* port in ports)
                s += (s.empty() ? "" : " + ") + toStd (port.portName);
            return s.empty() ? std::string ("none") : s;
        };

        return names (route.inputs) + " > " + names (route.outputs);
    }

    // AVAudioSessionCategoryOptionAllowBluetooth, named AllowBluetoothHFP from iOS 26.
    static constexpr NSUInteger headsetProfile = 0x4;

    using CategorySetter = BOOL (*) (id, SEL, AVAudioSessionCategory, AVAudioSessionCategoryOptions, NSError**);
    static CategorySetter setCategoryAsIOSDoes = nullptr;

    void keepBluetoothInFullQuality()
    {
        // JUCE sets the category every time it opens the device, with the headset profile
        // among its options: take it out of every category set, whoever sets it.
        static dispatch_once_t once;
        dispatch_once (&once, ^
        {
            Method method = class_getInstanceMethod ([AVAudioSession class], @selector (setCategory:withOptions:error:));
            setCategoryAsIOSDoes = (CategorySetter) method_getImplementation (method);

            method_setImplementation (method, imp_implementationWithBlock (
                ^BOOL (id session, AVAudioSessionCategory category, AVAudioSessionCategoryOptions options, NSError** error)
                {
                    return setCategoryAsIOSDoes (session, @selector (setCategory:withOptions:error:), category,
                                                 options & ~(AVAudioSessionCategoryOptions) headsetProfile, error);
                }));
        });
    }
}
