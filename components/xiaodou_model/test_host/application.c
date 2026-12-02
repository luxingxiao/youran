// Compile against the same native XML loader and VM used in firmware.
#include "lvglplus_source_native.h"
#include <assert.h>
#include <stdio.h>
#include <string.h>

static const char manifest[] =
    "{\"formatVersion\":1,\"lvglVersion\":\"9.5.0\",\"targets\":[{\"width\":320,\"height\":280}]}";
static const char dashboard[] = "<dashboard version='1'><page id='main'><button id='apply' text='Go' hidden='0'>"
                                "<on event='click' command='go'/></button></page></dashboard>";
static lvp_source *load(const char *xml) {
    char error[160];
    lvp_source *source = lvp_source_load(manifest, dashboard, xml, NULL, NULL, error, sizeof(error));
    if (!source)
        fprintf(stderr, "%s\n", error);
    return source;
}
static double number(lvp_context *ctx, const char *name) {
    int i = lvp_find(ctx, name);
    assert(i >= 0);
    return lvp_get(ctx, i)->number;
}

int main(void) {
    // A tracker and a moving target share no domain-specific firmware commands.
    lvp_source *tracker = load("<model version='1'><action name='go' guard='water &lt; 500'>"
                               "<set target='water' expression='water+250'/></action>"
                               "<computed name='remaining' expression='max(0,500-water)'/>"
                               "<signal name='water' type='integer'/></model>");
    assert(tracker);
    lvp_context *ctx = lvp_source_context(tracker);
    for (int i = 0; i < 3; ++i)
        lvp_command(ctx, "go");
    assert(number(ctx, "water") == 500 && number(ctx, "remaining") == 0);
    lvp_source_destroy(tracker);

    lvp_source *motion = load("<model version='1'><signal name='running' type='boolean'/>"
                              "<signal name='x'/><signal name='distance'/>"
                              "<action name='go'><set target='running' expression='!running'/></action>"
                              "<clock name='play' running='running'/>"
                              "<timer clock='play' intervalMs='50' command='step'/>"
                              "<action name='step'><set target='x' expression='clamp(x+2*cos(0),0,6)'/>"
                              "<set target='distance' expression='hypot(x,0)'/></action>"
                              "<computed name='reached' expression='x==6 ? 1 : (x==0 ? 0 : -1)'/></model>");
    assert(motion);
    ctx = lvp_source_context(motion);
    lvp_tick(ctx, 0);
    lvp_command(ctx, "go");
    lvp_tick(ctx, 100);
    assert(number(ctx, "x") == 4 && number(ctx, "distance") == 2 && number(ctx, "reached") == -1);
    lvp_tick(ctx, 150);
    assert(number(ctx, "x") == 6 && number(ctx, "reached") == 1);
    lvp_command(ctx, "go");
    lvp_tick(ctx, 500);
    assert(number(ctx, "play.ms") == 150 && lvp_timing(ctx).fired == 3);
    lvp_source_destroy(motion);

    assert(!load("<model version='1'><command name='go'/><timer intervalMs='50' command='go'/></model>"));
    assert(!load("<model version='1'><signal name='x'/><action name='go'>"
                 "<set target='x' expression='sqrt(1,2)'/></action></model>"));
    assert(!load("<model version='1'><signal name='n'/><action name='go'>"
                 "<set target='n' expression='1'/><set target='n' expression='2'/></action></model>"));
    assert(!load("<model version='1'><signal name='msg' type='string'/><action name='go'>"
                 "<set target='msg' expression='1'/></action></model>"));
    puts("PASS tracker, motion, pause, guard, atomic assignments and invalid program rejection");
}
