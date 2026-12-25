#include "demo/demo.h"
#include "demo/room_templates.h"
#include <algorithm>
#include <sstream>

namespace ol {
namespace {
bool guest(const DemoApp& a) {return a.net.mode==net_client && !a.net.lobby_owner;}
bool accept(DemoApp& a,BuildChange change,u64 peer,int request,bool own,EditAction action) {
    auto& e=a.editor;
    auto& s=e.scene;
    BuildObject previous;
    previous.kind=BuildKind::erase;
    previous.dimension=change.object.dimension;
    if (const auto* old=build_record(s,change.id)) previous=old->object;
    if (change.object.kind==BuildKind::source && change.object.dimension==a.hills_dimension) {
        s.error="Streamed terrain uses temporary handles";
        return false;
    }
    if (change.object.kind==BuildKind::asset || change.object.kind==BuildKind::sprite) editor_load_library(a);
    if (!build_apply(a.world,s,change)) return false;
    e.authors.push_back({peer,request});
    a.paused_scene_ready=false;
    if (!guest(a)) a.profile_dirty=true;
    if (!own || action==EditAction::play) {
        // An undo cannot step over another author's edit, even if we later
        // edit and undo the same object ourselves.
        for (auto* history:{&e.undo,&e.redo})
            for (auto& item:*history) if (item.undo.id==change.id) item.undo.expected=0;
        if (e.selected==change.id) {
            editor_select(e,change.id);
            if (!own) editor_status(e,"Updated by another builder");
        }
        return true;
    }
    const auto& r=*build_record(s,change.id);
    if (r.object.kind==BuildKind::area) {
        editor_visit(a,r.object.destination);
        e.drawer=false;
        editor_status(e,"Area created");
        return true;
    }
    if (action==EditAction::create) e.redo.clear();
    if (action==EditAction::undo || action==EditAction::redo) {
        auto& stack=action==EditAction::undo?e.undo:e.redo;
        if (!stack.empty()) stack.pop_back();
        // Consecutive edits of one object acquire fresh versions on undo.
        for (auto it=stack.rbegin();it!=stack.rend();++it) {
            if (it->undo.id==change.id) {
                if (it->undo.expected) it->undo.expected=r.version;
                break;
            }
        }
    }
    auto& dest=action==EditAction::undo?e.redo:e.undo;
    if (dest.size()==256) dest.erase(dest.begin());
    dest.push_back({{change.id,r.version,previous},r.object});
    if (!e.placing || action!=EditAction::create) editor_select(e,change.id);
    editor_status(e,action==EditAction::undo?"Undone":action==EditAction::redo?"Redone":"Saved to session");
    return true;
}
void read_delta(DemoApp& a,const NetBuildMessage& m,EditorSend send) {
    auto& e=a.editor;
    std::istringstream body(m.data);
    u32 total;
    bool shared;
    if (!(body>>total>>shared) || total>65536 || m.sequence<0) return;
    e.shared=shared;
    u32 index=u32(m.sequence);
    auto gap=[&]{
        e.synced=false;
        send(&a.net,a.net.host_peer_id,net_packet_build_request,0,"sync");
    };
    if (index>e.scene.journal.size()) {gap();return;}
    u64 peer;
    int request;
    while (body>>peer>>request) {
        std::string line;
        if (!std::getline(body,line) || index>=total) {gap();return;}
        if (index++<e.scene.journal.size()) continue;
        BuildChange change;
        const bool own=peer==a.net.local_peer_id && request>0 && request==e.pending;
        if (!build_decode(line,change) || !accept(a,change,peer,request,own,e.pending_action)) {
            editor_status(e,"Edit history mismatch. Rejoin with the same build.");
            e.synced=false;
            return;
        }
        if (own) e.pending=0;
    }
    e.synced=e.scene.journal.size()>=total;
}
}

void editor_status(EditorState& e,std::string text) {
    e.status=std::move(text);
    e.until=IsWindowReady()?GetTime()+3:0;
}
void editor_select(EditorState& e,u32 id) {
    e.field.clear();
    e.placing=e.dragging=e.linking=e.original=e.ghost=false;
    const auto* r=build_record(e.scene,id);
    if (!r || r->object.kind==BuildKind::erase) {e.selected=e.selected_version=0;return;}
    e.selected=id;
    e.selected_version=r->version;
    e.brush=r->object;
}

void editor_restore(DemoApp& a,std::string_view data) {
    auto& e=a.editor;
    e.scene.template_count=u32(room_template_names().size());
    e.scene.owner=&a;
    e.scene.populate=[](void* context,u32 dimension,u32 index) {
        return room_template_apply(*static_cast<DemoApp*>(context),dimension,index);
    };
    if (!data.empty()) editor_load_library(a);
    if (!build_replay(a.world,e.scene,data)) editor_status(e,e.scene.error);
    e.authors.resize(e.scene.journal.size());
    e.synced=!guest(a);
}

bool editor_change(DemoApp& a,BuildChange c,EditAction action,EditorSend send) {
    auto& e=a.editor;
    if (guest(a)) {
        if (!e.synced || e.pending || (!e.shared && action!=EditAction::play)) {
            editor_status(e,!e.shared?"Host has locked editing":"Waiting for host");
            return false;
        }
        e.next_request=e.next_request==2147483647?1:e.next_request+1;
        if (!send(&a.net,a.net.host_peer_id,net_packet_build_request,e.next_request,build_encode(c))) {
            editor_status(e,"Could not reach host");
            return false;
        }
        e.pending=e.next_request;
        e.pending_action=action;
        e.requested_at=IsWindowReady()?GetTime():0;
        return true;
    }
    if (accept(a,c,a.net.local_peer_id,0,true,action)) return true;
    editor_status(e,e.scene.error);
    return false;
}
bool editor_history(DemoApp& a,bool redo,EditorSend send) {
    auto& e=a.editor;
    auto& stack=redo?e.redo:e.undo;
    if (stack.empty()) return false;
    const auto change=stack.back().undo;
    const auto* r=build_record(e.scene,change.id);
    if (!r || r->version!=change.expected) {
        stack.pop_back();
        editor_status(e,"Skipped a shared change");
        return false;
    }
    return editor_change(a,change,redo?EditAction::redo:EditAction::undo,send);
}

void editor_sync(DemoApp& a,EditorSend send) {
    auto& net=a.net;
    if (!net.in_lobby) return;
    auto& e=a.editor;
    auto& scene=e.scene;
    if (guest(a)) {
        for (auto& m:net.build_messages) {
            if (m.peer!=net.host_peer_id) continue;
            if (m.type==net_packet_build_delta) read_delta(a,m,send);
            if (m.type==net_packet_build_reject && m.sequence==e.pending) {
                editor_status(e,m.data);
                e.pending=0;
            }
        }
        net.build_messages.clear();
        if (e.pending && IsWindowReady() && GetTime()-e.requested_at>12) {
            e.pending=0;
            editor_status(e,"Request timed out. Check the scene.");
        }
        return;
    }
    if (!net.lobby_owner) return;
    auto& cursors=e.cursors;
    const auto present=[&](u64 peer){
        return peer && std::find(net.peer_ids.begin(),net.peer_ids.begin()+net.peer_count,peer)!=net.peer_ids.begin()+net.peer_count;
    };
    for (auto& c:cursors) if (!present(c.peer)) c={};
    for (auto& m:net.build_messages) {
        if (m.type!=net_packet_build_request || !present(m.peer)) continue;
        if (m.sequence==0 && m.data=="sync") {
            for (auto& c:cursors) if (c.peer==m.peer) c={};
            continue;
        }
        BuildChange change;
        if (m.sequence<=0 || !build_decode(m.data,change)) continue;
        // A switch may still be used in a locked world, but the only permitted
        // mutation is a toggle of that exact switch.
        const auto* old=build_record(scene,change.id);
        bool toggle=false;
        if (old && build_switch(old->object)) {
            auto next=old->object;
            next.count=scene.channels[next.channel]?1:2;
            toggle=build_encode({change.id,old->version,next})==m.data;
        }
        if (!e.shared && !toggle) {
            send(&net,m.peer,net_packet_build_reject,m.sequence,"Host has locked editing");
            continue;
        }
        if (!accept(a,change,m.peer,m.sequence,false,EditAction::create))
            send(&net,m.peer,net_packet_build_reject,m.sequence,scene.error);
    }
    net.build_messages.clear();
    for (u32 i=0;i<net.peer_count;++i) {
        const u64 peer=net.peer_ids[i];
        if (!peer) continue;
        auto cursor=std::find_if(cursors.begin(),cursors.end(),[&](auto& c){return c.peer==peer;});
        if (cursor==cursors.end()) cursor=std::find_if(cursors.begin(),cursors.end(),[](auto& c){return !c.peer;});
        if (cursor==cursors.end()) continue;
        cursor->peer=peer;
        if (cursor->ready && cursor->shared==e.shared && cursor->sent==scene.journal.size()) continue;
        std::string packet=std::to_string(scene.journal.size())+" "+std::to_string(e.shared)+"\n";
        u32 n=cursor->sent;
        while (n<scene.journal.size() && packet.size()<32000) {
            const auto author=e.authors[n];
            packet+=std::to_string(author.peer)+" "+std::to_string(author.request)+" "+scene.journal[n]+"\n";
            ++n;
        }
        if (send(&net,peer,net_packet_build_delta,int(cursor->sent),packet)) {
            cursor->sent=n;
            cursor->shared=e.shared;
            cursor->ready=true;
        }
    }
}

bool editor_use_switch(DemoApp& a) {
    if (a.editor.scene.records.empty() || !a.actions.use || (a.editor.active && !a.editor.first_person)) return false;
    auto* d=world_get_dimension(&a.world,a.dimension_id);
    auto* p=arena_get(&d->players,a.local_player_id);
    auto view=demo_player_view(&a,d,p);
    auto ray=demo_interaction_ray(&a,worldpos_offset(view.anchor,{0,view.eye_height,0},d->chunk_size_m),
                                  forward_from_angles(view.yaw,view.pitch),3.f);
    auto& scene=a.editor.scene;
    const u32 id=build_pick(scene,ray.origin.dimension,ray.mesh_id,ray.sprite_id);
    const auto* r=build_record(scene,id);
    if (!r || !build_switch(r->object)) return false;
    auto next=r->object;
    next.count=scene.channels[next.channel]?1:2;
    editor_change(a,{id,r->version,next},EditAction::play);
    a.actions.use=false;
    return true;
}
} // namespace ol
