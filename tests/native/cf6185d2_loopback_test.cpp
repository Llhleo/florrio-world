#include "candidate_garden_session.hpp"

#include <boost/asio.hpp>
#include <boost/beast.hpp>
#include <boost/beast/websocket.hpp>
#include <future>
#include <iostream>
#include <stdexcept>
#include <thread>

namespace {
using namespace florr;
namespace cf=wire::candidate::cf6185d2;
namespace asio=boost::asio;
namespace beast=boost::beast;
namespace http=beast::http;
namespace websocket=beast::websocket;
using tcp=asio::ip::tcp;
using Bytes=cf::Codec::Bytes;
constexpr std::string_view route="/world/socket/world-map-0";
constexpr std::string_view origin="http://localhost:17897";

void require(bool truth,const char* detail) { if (!truth) throw std::runtime_error(detail); }

template<class Stream>
void send(Stream& ws,const Bytes& bytes) { ws.write(asio::buffer(bytes)); }

template<class Stream>
Bytes read(Stream& ws) {
  beast::flat_buffer buffer;
  ws.read(buffer);
  if (!ws.got_binary() || buffer.size()>8192) throw std::runtime_error("Invalid fixture socket frame");
  const auto data=buffer.data();
  const auto* begin=static_cast<const std::uint8_t*>(data.data());
  return Bytes(begin,begin+data.size());
}

void server(tcp::acceptor& listener,candidate_test::LocalProofSession& session) {
  auto wrong=listener.accept();
  {
    beast::flat_buffer buffer; http::request_parser<http::empty_body> request;
    request.header_limit(4096);
    http::read(wrong,buffer,request);
    const auto& req=request.get();
    require(req[http::field::origin]!=origin,"negative control used allowed Origin");
    http::response<http::empty_body> forbidden{http::status::forbidden,11};
    forbidden.keep_alive(false); forbidden.prepare_payload(); http::write(wrong,forbidden);
    wrong.close();
  }
  auto socket=listener.accept();
  beast::flat_buffer buffer; http::request_parser<http::empty_body> request;
  request.header_limit(4096);
  http::read(socket,buffer,request);
  const auto& req=request.get();
  require(req.target()==route && req[http::field::origin]==origin && websocket::is_upgrade(req),
          "candidate socket scope mismatch");
  websocket::stream<tcp::socket> ws(std::move(socket));
  ws.read_message_max(8192); ws.binary(true); ws.accept(req);
  const core::ConnectionId transport(10);
  try {
    for (const auto& frame:session.open(transport,read(ws))) send(ws,frame);
    for (int i=0;i<4;++i) {
      const auto result=session.receive(transport,read(ws));
      require(result.size()==1,"expected one authoritative reply");
      send(ws,result[0]);
    }
    beast::flat_buffer end;
    boost::system::error_code ec;
    ws.read(end,ec);
    require(ec==websocket::error::closed,"fixture did not close cleanly");
  } catch (...) {
    session.close(transport);
    throw;
  }
  session.close(transport);
}

void client(asio::io_context& io,tcp::endpoint endpoint) {
  const auto host=std::string("127.0.0.1:")+std::to_string(endpoint.port());
  {
    tcp::socket wrong(io); wrong.connect(endpoint);
    http::request<http::empty_body> req{http::verb::get,route,11};
    req.set(http::field::host,host); req.set(http::field::origin,"http://localhost:17898");
    http::write(wrong,req);
    beast::flat_buffer buffer; http::response<http::empty_body> response;
    http::read(wrong,buffer,response);
    require(response.result()==http::status::forbidden,"unexpected Origin was accepted");
  }
  websocket::stream<tcp::socket> ws(io);
  ws.next_layer().connect(endpoint);
  ws.set_option(websocket::stream_base::decorator([](websocket::request_type& request) {
    request.set(http::field::origin,origin);
  }));
  ws.handshake(host,route); ws.binary(true);
  send(ws,wire::Writer{}.u8(48).cstring(cf::protocol_version).cstring("").cstring(cf::resource_build).bytes);
  cf::Codec codec;
  for (int i=0;i<2;++i) require(codec.decode_server(read(ws))[0]==5,"wrong profile framing");
  const auto issue=[&](wire::Writer inner,unsigned tick,unsigned expected_ack) {
    cf::transform_reliable_payload(inner.bytes);
    send(ws,codec.encode_client(wire::Writer{}.u8(1).varuint(1).append(inner.bytes).bytes));
    const auto frame=codec.decode_server(read(ws));
    wire::Reader reply(frame);
    require(reply.u8()==1 && reply.varuint()==1 && reply.varuint()==tick && reply.varuint()==expected_ack,
            "wrong authoritative epoch/tick/ack");
  };
  issue(wire::Writer{}.varuint(1).varuint(30),1,1);
  issue(wire::Writer{}.varuint(2).varuint(83).u8(1).u8(1).cstring("fixture").cstring("").cstring("en"),2,2);
  issue(wire::Writer{}.varuint(6).varuint(104).u8(1),3,6);
  issue(wire::Writer{}.varuint(7).varuint(7).varuint(4).f32(0).f32(100).u8(255).f32(1),4,7);
  ws.close(websocket::close_code::normal);
}
}

int main(int argc,char** argv) {
  try {
    if (argc!=2) return 2;
    asio::io_context io;
    tcp::acceptor listener(io,{asio::ip::address_v4::loopback(),0});
    const auto endpoint=listener.local_endpoint();
    candidate_test::GardenAuthority garden(argv[1]);
    candidate_test::LocalProofSession session(garden);
    std::packaged_task<void()> worker([&]{server(listener,session);});
    auto completed=worker.get_future();
    std::jthread thread(std::move(worker));
    client(io,endpoint);
    completed.get();
    require(garden.player().has_value() &&
            garden.player()->position.x>garden.world().map().spawn_point().x,
            "No authoritative movement through the OS socket");
    std::cout << "Candidate loopback: strict Origin, actual WS frames, Garden Ready and motion passed\n";
  } catch (const std::exception& e) { std::cerr<<e.what()<<'\n'; return 1; }
}
