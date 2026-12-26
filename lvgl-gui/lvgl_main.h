#ifndef LVGL_MAIN_H_H____
#define LVGL_MAIN_H_H____


#if defined(__cplusplus)||defined(c_plusplus)
extern "C"{
#endif

 int LvglService(int w, int h);
 int the_tick_to_extern(void);
 void RequestUpgradeUI(void);

#if defined(__cplusplus)||defined(c_plusplus)
}
#endif

#endif
