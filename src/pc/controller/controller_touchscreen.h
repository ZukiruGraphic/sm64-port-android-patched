#ifndef CONTROLLER_TOUCHSCREEN_H
#define CONTROLLER_TOUCHSCREEN_H
#ifdef TOUCH_CONTROLS

struct TouchEvent {
    int touchID; //Should not be 0
    float x, y; //Should be from 0 to 1
};

void touch_down(struct TouchEvent* event);
void touch_motion(struct TouchEvent* event);
void touch_up(struct TouchEvent* event);
void touchscreen_queue_dialog_advance(void);
int touchscreen_consume_dialog_advance(void);
void touchscreen_clear_dialog_advance(void);

extern struct ControllerAPI controller_touchscreen;

#endif
#endif
