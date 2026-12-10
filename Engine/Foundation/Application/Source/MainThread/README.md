# Source/MainThread

The MainThreadQueue behind `Public/MainThreadQueue.hpp`: tasks posted from any thread, run on the main thread at the
EndOfFrame (APP-1, Phase A slice 1). Its storage is Core's `MpscQueue<Task>`.
