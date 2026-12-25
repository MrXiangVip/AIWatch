package com.packages.mqchat;

import java.io.*;
import java.net.*;
import java.nio.charset.StandardCharsets;
import java.nio.file.*;
import java.security.KeyStore;
import java.util.*;
import java.util.concurrent.*;
import javax.net.ssl.*;
import com.packages.mqchat.PeerProtocol.*;

/** Loopback-only MQTT test fixture, NOT a production broker or a shipped client. */
public final class InteropPeer {
    private static final String UUID_TEXT="12345678-1234-4234-8234-123456789abc";
    private static final String TEXT="Android 与手表互通 👋";
    private static final String FREE_TEXT="自由输入 English 123 \"hello\" 👋\n第二行";
    private static final String REPLY="Java 回复：收到 👋"+String.join("",Collections.nCopies(250,"中文"));
    private static Path dir;
    private static final List<Connection> clients=new CopyOnWriteArrayList<>();
    private static final Map<String,byte[]> retained=new ConcurrentHashMap<>();
    private static final Map<String,byte[]> replies=new ConcurrentHashMap<>();
    private static final Map<String,PendingReply> pendingReplies=new ConcurrentHashMap<>();
    private static final class PendingReply {
        final String topic, uuid; final byte[] bytes;
        PendingReply(String topic,String uuid,byte[] bytes){this.topic=topic;this.uuid=uuid;this.bytes=bytes;}
    }
    private static Identity self;
    private static PeerMqtt peer;
    private static String request;

    private static void array(PrintWriter out,String name,byte[] bytes) {
        out.print("inline const unsigned char "+name+"[]={");
        for(int i=0;i<bytes.length;i++){if(i%24==0)out.println();out.print((bytes[i]&255)+",");}
        out.println("};");
    }
    private static void prepare()throws Exception {
        Identity generated=Identity.create();
        self=new Identity(UUID_TEXT,"Java-测试👋",new byte[0],generated.key,generated.secret);
        byte[] packet=PeerProtocol.encode(self,"CHAT",UUID.randomUUID().toString(),self.uuid,"",PeerProtocol.encrypt(self,TEXT));
        String cert=new String(Files.readAllBytes(dir.resolve("ca.pem")),StandardCharsets.US_ASCII);
        try(PrintWriter out=new PrintWriter(Files.newBufferedWriter(dir.resolve("mqchat_probe_vectors.hpp"),StandardCharsets.UTF_8))){
            out.println("#pragma once\nnamespace aiwatch::mqchat::probe {");
            out.println("inline constexpr char Uuid[]=\""+self.uuid+"\";");
            out.println("inline constexpr char Name[]=u8\""+self.name+"\";");
            out.println("inline constexpr char Code[]=\""+self.code()+"\";");
            out.println("inline constexpr char Text[]=u8\""+TEXT+"\";");
            out.println("inline constexpr char Reply[]=u8\""+REPLY+"\";");
            String preview=REPLY;
            while(preview.getBytes(StandardCharsets.UTF_8).length>160)preview=preview.substring(0,preview.offsetByCodePoints(preview.length(),-1));
            out.println("inline constexpr char Preview[]=u8\""+preview+"\";");
            out.println("inline constexpr long long Epoch="+(System.currentTimeMillis()/1000)+";");
            out.println("inline constexpr char Ca[]=R\"MQCERT("+cert+")MQCERT\";");
            array(out,"PublicKey",self.key);array(out,"PrivateKey",self.secret);array(out,"Packet",packet);
            out.println("}");
        }
        Files.write(dir.resolve("java-pub.der"),self.key);Files.write(dir.resolve("java-key.der"),self.secret);
        System.out.println("JAVA_FIXTURES_READY code="+self.code());
    }
    private static void load()throws Exception {
        self=new Identity(UUID_TEXT,"Java-测试👋",new byte[0],Files.readAllBytes(dir.resolve("java-pub.der")),Files.readAllBytes(dir.resolve("java-key.der")));
    }
    private static void publish(String topic,byte[] bytes,boolean retain)throws Exception {
        peer.publish(UUID.randomUUID().toString(),topic,bytes,retain);
    }
    private static byte[] envelope(String type,String to,String ref,String text)throws Exception {
        return PeerProtocol.encode(self,type,UUID.randomUUID().toString(),to,ref,text);
    }
    private static void received(String topic,byte[] bytes,boolean retain)throws Exception {
        if(bytes.length==0)return;Envelope e=PeerProtocol.decode(bytes);if(e.from.uuid.equals(self.uuid))return;
        if(topic.equals(PeerProtocol.inbox(self.uuid,e.from.uuid))&&e.type.equals("REQUEST")){
            request=e.id;peer.subscribe(PeerProtocol.room(self.uuid,e.from.uuid));
            publish(PeerProtocol.inbox(e.from.uuid,self.uuid),envelope("ACCEPT",e.from.uuid,e.ref,""),true);
            System.out.println("JAVA_FRIEND_ACCEPTED");
        }else if(topic.equals(PeerProtocol.room(self.uuid,e.from.uuid))&&e.to.equals(self.uuid)&&e.type.equals("CHAT")){
            String text=PeerProtocol.decrypt(self,e.body);
            if(!TEXT.equals(text)&&!FREE_TEXT.equals(text)&&!Arrays.asList("收到","好的","稍后回复","我在路上").contains(text))throw new AssertionError("Wrong watch plaintext");
            if(FREE_TEXT.equals(text))System.out.println("JAVA_FREE_TEXT_OK");
            else if(!TEXT.equals(text))System.out.println("JAVA_QUICK_REPLY_OK");
            System.out.println("JAVA_WATCH_CHAT_OK");
            // A real PeerSession retains its outgoing reply until peer delivery.
            // Replay the SAME envelope when the watch retries after a dropped connection.
            byte[] reply=replies.get(e.id);
            if(reply==null){
                if(replies.size()>=32)throw new AssertionError("Test reply cache full");
                String replyId=UUID.randomUUID().toString();
                reply=PeerProtocol.encode(self,"CHAT",replyId,e.from.uuid,"",PeerProtocol.encrypt(e.from,REPLY));
                replies.put(e.id,reply);pendingReplies.put(replyId,new PendingReply(topic,e.from.uuid,reply));
            }
            publish(topic,reply,false);publish(topic,reply,false); // duplicate delivery must be idempotent
            if(!Files.exists(dir.resolve("hold-receipts")))publish(topic,envelope("DELIVERED",e.from.uuid,e.id,""),false);
        }else if(e.type.equals("DELIVERED")){
            PendingReply pending=pendingReplies.get(e.ref);
            if(pending!=null&&e.to.equals(self.uuid)&&pending.uuid.equals(e.from.uuid)&&pending.topic.equals(topic))pendingReplies.remove(e.ref);
            System.out.println("JAVA_WATCH_RECEIPT_OK");
        }
    }
    private static boolean matches(String filter,String topic){
        String[] a=filter.split("/",-1),b=topic.split("/",-1);if(a.length!=b.length)return false;
        for(int i=0;i<a.length;i++)if(!a[i].equals("+")&&!a[i].equals(b[i]))return false;return true;
    }
    private static void route(String topic,byte[] payload,boolean retain)throws Exception {
        if(retain){if(payload.length==0)retained.remove(topic);else retained.put(topic,payload.clone());}
        for(Connection c:clients)if(c.matches(topic))c.message(topic,payload,false);
    }
    private static final class Connection implements Runnable {
        final Socket socket;final Set<String> filters=ConcurrentHashMap.newKeySet();int sequence=1;
        Connection(Socket socket){this.socket=socket;}
        boolean matches(String topic){for(String f:filters)if(InteropPeer.matches(f,topic))return true;return false;}
        synchronized void write(int header,byte[] bytes)throws IOException{
            OutputStream out=socket.getOutputStream();out.write(header);int n=bytes.length;
            do{int digit=n%128;n/=128;out.write(n>0?digit|128:digit);}while(n>0);out.write(bytes);out.flush();
        }
        void message(String topic,byte[] payload,boolean retain)throws IOException{
            ByteArrayOutputStream b=new ByteArrayOutputStream();DataOutputStream out=new DataOutputStream(b);
            MqttClient.utf(out,topic);out.writeShort(sequence++);out.write(payload);write(retain?0x33:0x32,b.toByteArray());
        }
        public void run(){try{
            socket.setSoTimeout(1000);((SSLSocket)socket).startHandshake();
            for(;;){MqttClient.Packet p=MqttClient.read(socket.getInputStream());if(p==null)continue;int type=p.header>>4;
                DataInputStream in=new DataInputStream(new ByteArrayInputStream(p.data));
                if(type==1){write(0x20,new byte[]{0,0});}
                else if(type==8){int id=in.readUnsignedShort();ByteArrayOutputStream ack=new ByteArrayOutputStream();ack.write(id>>8);ack.write(id);
                    while(in.available()>0){String filter=in.readUTF();in.readUnsignedByte();filters.add(filter);ack.write(1);
                        for(Map.Entry<String,byte[]> entry:retained.entrySet())if(InteropPeer.matches(filter,entry.getKey()))message(entry.getKey(),entry.getValue(),true);}
                    write(0x90,ack.toByteArray());
                }else if(type==10){int id=in.readUnsignedShort();while(in.available()>0)filters.remove(in.readUTF());write(0xb0,new byte[]{(byte)(id>>8),(byte)id});}
                else if(type==3){String topic=in.readUTF();int qos=(p.header>>1)&3;int id=qos>0?in.readUnsignedShort():0;byte[] bytes=new byte[in.available()];in.readFully(bytes);
                    if(qos==1)write(0x40,new byte[]{(byte)(id>>8),(byte)id});route(topic,bytes,(p.header&1)!=0);
                }else if(type==12)write(0xd0,new byte[0]);else if(type==14)break;
            }
        }catch(Exception e){if(!(e instanceof EOFException)&&!(e instanceof SocketException))System.err.println("TEST_BROKER: "+e);}
        finally{clients.remove(this);try{socket.close();}catch(IOException ignored){}}}
    }
    public static void main(String[] args)throws Exception {
        dir=Paths.get(args[1]);if(args[0].equals("prepare")){prepare();return;}load();
        KeyStore store=KeyStore.getInstance("PKCS12");try(InputStream in=Files.newInputStream(dir.resolve("broker.p12"))){store.load(in,"mqchat-test-only".toCharArray());}
        KeyManagerFactory km=KeyManagerFactory.getInstance(KeyManagerFactory.getDefaultAlgorithm());km.init(store,"mqchat-test-only".toCharArray());
        TrustManagerFactory tm=TrustManagerFactory.getInstance(TrustManagerFactory.getDefaultAlgorithm());tm.init(store);
        SSLContext ssl=SSLContext.getInstance("TLSv1.2");ssl.init(km.getKeyManagers(),tm.getTrustManagers(),null);SSLContext.setDefault(ssl);
        SSLServerSocket server=(SSLServerSocket)ssl.getServerSocketFactory().createServerSocket(18883,8,InetAddress.getByName("127.0.0.1"));
        Thread acceptor=new Thread(()->{for(;;)try{Connection c=new Connection(server.accept());clients.add(c);Thread t=new Thread(c,"test-mqtt");t.setDaemon(true);t.start();}catch(IOException e){return;}},"test-broker");acceptor.setDaemon(true);acceptor.start();
        final CountDownLatch ready=new CountDownLatch(1);
        peer=new PeerMqtt("127.0.0.1",18883,true,"mqchat-java-test",PeerProtocol.status(self.uuid),envelope("PRESENCE","","session","offline"),new PeerMqtt.Listener(){
            public void state(boolean ok,String detail){if(ok)try{publish(PeerProtocol.directory(self.code()),envelope("PROFILE","","",""),true);ready.countDown();}catch(Exception e){e.printStackTrace();}}
            public void message(String topic,byte[] bytes,boolean retain){try{received(topic,bytes,retain);}catch(Throwable e){e.printStackTrace();System.out.println("JAVA_INTEROP_FAILED");}}
            public void acknowledged(String id){}
        });peer.subscribe(PeerProtocol.inbox(self.uuid));peer.start();
        if(!ready.await(20,TimeUnit.SECONDS))throw new IOException("Java peer not ready");
        Executors.newSingleThreadScheduledExecutor(r->{Thread t=new Thread(r,"test-reply-outbox");t.setDaemon(true);return t;})
            .scheduleWithFixedDelay(()->{for(PendingReply p:pendingReplies.values())try{publish(p.topic,p.bytes,false);}catch(Exception e){System.err.println("TEST_REPLY_RETRY: "+e);}},5,5,TimeUnit.SECONDS);
        System.out.println("LOCAL_TLS_MQTT_READY");new CountDownLatch(1).await();
    }
}
