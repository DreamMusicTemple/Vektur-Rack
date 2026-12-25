#import <AudioToolbox/AudioToolbox.h>
#import <CoreAudioKit/CoreAudioKit.h>

@interface VekturSynthAudioUnit : AUAudioUnit
@end

@interface VekturSynthViewController : AUViewController <AUAudioUnitFactory>
@end
