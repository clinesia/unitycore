#include "protocol_v2_fixture.h"

using namespace fixture;
using unity::offline::protocol::Status;

void framing() {
    const auto hello = frame(2,1,1,{},greeting(known));
    for (std::size_t i = 0; i < hello.size(); ++i) {
        require(decodeFrame(Bytes(hello).first(i),false).status == Status::NeedMore, "partial prefix");
        require(decodeFrame(Bytes(hello).first(i)).status == Status::Truncated, "final truncated");
    }
    require(decodeFrame(hello).status == Status::Ok, "complete hello");
    auto combined = hello; append(combined,hello);
    require(decodeFrame(combined).consumed == hello.size(), "coalesced frames");
    require(decodeFrame(Bytes(combined).subspan(hello.size())).status == Status::Ok, "second frame");
    require(decodeFrame(frame(2,5,2,id(1),Buffer(256))).status == Status::Ok, "max frame");
    require(decodeFrame(frame(2,5,2,id(1),Buffer(257))).status == Status::PayloadLimit, "oversize frame");
    require(decodeFrame(frame(2,7,1,id(1))).status == Status::UnsupportedType, "reserved frame");
    auto bad = hello; bad.back() = '/';
    require(decodeFrame(bad).status == Status::InvalidPayload, "bad text");
    bad = hello; bad[42] = 64;
    require(decodeFrame(bad).status == Status::InvalidPayload, "bad string length");
    auto assign = message(Kind::Assign,1,id(1),eventBody(1,1,1));
    for (std::size_t i = 0; i < assign.size(); ++i)
        require(decodeMessage(Bytes(assign).first(i)).error != Error::None, "truncated asset");
    require(decodeMessage(assign).error == Error::None, "valid assignment");
    assign.push_back(0);
    require(decodeMessage(assign).error == Error::Malformed, "trailing asset");
    assign.pop_back(); assign[1] = 1;
    require(decodeMessage(assign).error == Error::Malformed, "reserved flags");
    assign[0] = 14;
    require(decodeMessage(assign).error == Error::UnsupportedKind, "reserved kind");
    for (const auto asset : {std::string("/invalid"), std::string(65,'a')})
        require(decodeMessage(message(Kind::Assign,1,id(1),eventBody(1,1,1,1,asset))).error == Error::Malformed, "invalid identifier");
    for (unsigned code = 0; code <= 22; ++code) {
        const auto error = static_cast<Error>(code);
        const auto encoded = encodeError(id(1),3,error,7,fatalDefault(error));
        const auto decoded = decodeMessage(encoded);
        require(decoded.error == Error::None && number(decoded.message.body.first(2)) == code &&
            number(decoded.message.body.subspan(2,8)) == 7 && (decoded.message.body[10] != 0) == fatalDefault(error), "error round trip");
    }
    require(fatalDefault(static_cast<Error>(22)), "reserved error fatal");
}
void negotiation() {
    Link link;
    require(link.begin(known,known), "begin");
    const auto hello = frame(2,1,1,{},greeting(known | (1ull<<40)));
    require(link.accept(client,hello) == Status::Ok, "unknown offered bit");
    require(link.accept(server,frame(2,2,1,id(1),greeting(known))) == Status::Ok &&
        link.capabilities() == known, "known intersection");
    require(link.accept(client,frame(2,3,2,id(1))) == Status::Ok, "heartbeat");
    require(link.accept(server,frame(2,4,2,id(1))) == Status::Ok, "independent ack");
    require(link.accept(client,frame(2,3,2,id(1))) == Status::WrongSequence && !link.active(), "repeat closes");
    require(link.begin(known,liveness), "new link");
    require(link.accept(client,hello) == Status::Ok, "offer");
    require(link.accept(server,frame(2,2,1,id(2),greeting(liveness))) == Status::Ok, "restricted grant");
    require(link.accept(client,frame(2,5,2,id(2),Buffer(26))) == Status::UnexpectedType, "ungranted channel");
    require(link.begin(known,known), "new probe");
    require(link.accept(client,frame(2,1,1,{},greeting(known,3,4))) == Status::UnsupportedVersion, "no range overlap");
    require(link.begin(known,known) && link.accept(client,hello) == Status::Ok, "probe");
    unity::offline::protocol::Connection v1Peer;
    require(v1Peer.begin() && v1Peer.accept(client,hello) == Status::UnsupportedVersion && v1Peer.closed(), "v1 peer rejects probe");
    require(link.legacyPeerClosedBeforeReply() && !link.legacyPeerClosedBeforeReply(), "single explicit fallback");
    const Buffer version{'1','.','0'};
    require(link.accept(client,frame(1,1,1,{},version)) == Status::Ok, "v1 hello");
    require(link.accept(server,frame(1,2,1,id(3),version)) == Status::Ok &&
        link.active() && link.capabilities() == 0, "legacy no authority");
    require(link.accept(client,frame(2,3,2,id(3))) == Status::UnsupportedVersion, "mixed version closes");
    require(link.begin(known,known) && link.accept(client,frame(1,1,1,{},version)) == Status::Ok &&
        link.accept(server,frame(1,2,1,id(4),version)) == Status::Ok, "direct v1 accepted");
    link.close();
    require(link.begin(known,known) && link.accept(client,hello) == Status::UnsupportedVersion, "no repeated probe without evidence");
    require(link.begin(known,known,Reprobe::NewLauncherObserved) && link.accept(client,hello) == Status::Ok, "fresh probe after explicit evidence");
    require(link.accept(server,frame(2,2,1,id(5),greeting(known | (1ull<<40)))) == Status::InvalidPayload, "unknown grant rejected");
    std::uint64_t seq = 1;
    require(advance(seq,2) == Status::WrongSequence && seq == 1, "gap");
    require(advance(seq,1) == Status::Ok && advance(seq,1) == Status::WrongSequence, "decrease");
    seq = UINT64_MAX;
    require(advance(seq,UINT64_MAX) == Status::SequenceExhausted && seq == 0 &&
        advance(seq,1) == Status::WrongSequence, "no wrap");
    FreshIds<2> history;
    require(history.insert(id(1)) && !history.insert(id(1)) && history.insert(id(2)) &&
        !history.insert(id(3)), "freshness history fails closed without eviction");
}
int main() {
    try {
        framing(); negotiation();
        std::cout << "PASS v2 framing, negotiation, sequence and error contracts\n";
        return 0;
    } catch (const std::exception& e) { std::cerr << e.what() << '\n'; return 1; }
}
