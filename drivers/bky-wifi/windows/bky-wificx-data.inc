/* SPDX-License-Identifier: GPL-2.0-only
 * NetAdapterCx descriptors are touched only in its queue callbacks. Hardware
 * polling runs in a separate serialized PASSIVE work item, never at DISPATCH.
 */
EVT_WDF_WORKITEM DataWork;
EVT_WDF_TIMER DataTimer;
EVT_PACKET_QUEUE_START QueueStart;
EVT_PACKET_QUEUE_STOP QueueStop;
static void ScheduleData(BKY_WIFI_CX *c)
{
    if(!c->Stopping && !InterlockedCompareExchange(&c->DataQueued,1,0))WdfWorkItemEnqueue(c->DataWork);
}
void DataTimer(WDFTIMER timer)
{
    BKY_WIFI_CX *c=Cx(WdfTimerGetParentObject(timer));
    if(BkyWifiNativeReady(c->Device))ScheduleData(c);
}
void DataWork(WDFWORKITEM work)
{
    BKY_WIFI_CX *c=Cx(WdfWorkItemGetParentObject(work));unsigned tx_count=0,received=0,capacity=0,generation;
    NTSTATUS result=STATUS_DEVICE_NOT_READY;
    WdfWaitLockAcquire(c->Hardware,NULL);
    WdfSpinLockAcquire(c->Lock);
    generation=c->LinkGeneration;
    if(c->RxTail-c->RxHead<=RTL_NUMBER_OF(c->RxData))capacity=RTL_NUMBER_OF(c->RxData)-(c->RxTail-c->RxHead);
    if(c->TxActive && c->TxState==1 && !c->Stopping) {
        if(c->TxGeneration!=generation){c->TxState=2;c->TxStatus=STATUS_CANCELLED;}
        else {
            tx_count=c->TxCount;
            for(unsigned n=0;n<tx_count;n++)c->TxStage[n]=c->TxData[n];
            c->TxState=3;
        }
    }
    WdfSpinLockRelease(c->Lock);
    if(!c->Stopping && BkyWifiNativeReady(c->Device) && BkyWifiNativeLink(c->Device)->associated)
        result=BkyWifiNativeService(c->Device,tx_count?c->TxStage:NULL,tx_count,c->RxStage,capacity,&received);
    BOOLEAN lost=BkyWifiNativeLink(c->Device)->disconnected!=0 && !c->LinkLost;
    if(lost){c->LinkLost=1;BkyWifiNativeDisconnect(c->Device);LinkState(c,FALSE);Disassociation(c);}
    if(NT_SUCCESS(result) && !lost)PollLinkInfo(c);
    WdfWaitLockRelease(c->Hardware);
    WdfSpinLockAcquire(c->Lock);
    if(generation!=c->LinkGeneration){received=0;result=STATUS_CANCELLED;}
    if(tx_count && c->TxState==3){c->TxState=2;c->TxStatus=result;}
    for(unsigned n=0;n<received;n++) {
        if(!bky_wifi_receive_accept(&c->Receive,c->Mac,c->RxStage[n].payload,c->RxStage[n].bytes)){c->DataDrops++;continue;}
        if(c->RxTail-c->RxHead==RTL_NUMBER_OF(c->RxData)){c->DataDrops++;break;}
        c->RxData[c->RxTail++%RTL_NUMBER_OF(c->RxData)]=c->RxStage[n];
    }
    NETPACKETQUEUE notify_tx=c->TxActive && c->TxState==2?c->Tx:NULL;
    NETPACKETQUEUE notify_rx=c->RxActive && c->RxHead!=c->RxTail?c->Rx:NULL;
    /* Notification APIs are HIGH_LEVEL-safe and only schedule the queue.
     * Keep the lifetime/active check serialized with its stop callback. */
    if(!c->Stopping) {
        if(notify_tx)NetTxQueueNotifyMoreCompletedPacketsAvailable(notify_tx);
        if(notify_rx)NetRxQueueNotifyMoreReceivedPacketsAvailable(notify_rx);
    }
    WdfSpinLockRelease(c->Lock);
    InterlockedExchange(&c->DataQueued,0);
    /* Advance can post the next TCP ACK while the previous notification is
     * delivered, before DataQueued clears. Recheck after releasing ownership
     * so this wakeup cannot be lost until the next10ms polling tick.
     * Continue a receive burst while host staging has room; the next empty
     * pass returns to the normal idle timer instead of spinning. */
    WdfSpinLockAcquire(c->Lock);
    BOOLEAN again=!c->Stopping && ((c->TxActive && c->TxState==1) ||
        ((received>=8 || (capacity && received==capacity)) && c->RxActive &&
         c->RxTail-c->RxHead<RTL_NUMBER_OF(c->RxData)));
    WdfSpinLockRelease(c->Lock);
    if(again)ScheduleData(c);
}
void Advance(NETPACKETQUEUE queue)
{
    BKY_CX_QUEUE *q=CxQueue(queue);BKY_WIFI_CX *c=q->Owner;
    NET_RING *packets=NetRingCollectionGetPacketRing(q->Rings),*fragments=NetRingCollectionGetFragmentRing(q->Rings);
    WdfSpinLockAcquire(c->Lock);
    if(q->Receive) {
        while(c->RxActive && c->RxHead!=c->RxTail && packets->BeginIndex!=packets->EndIndex && fragments->BeginIndex!=fragments->EndIndex) {
            unsigned at=packets->BeginIndex,fi=fragments->BeginIndex;
            NET_PACKET *packet=NetRingGetPacketAtIndex(packets,at);
            NET_FRAGMENT *fragment=NetRingGetFragmentAtIndex(fragments,fi);
            struct bky_wifi_ethernet *source=&c->RxData[c->RxHead%RTL_NUMBER_OF(c->RxData)];
            RtlZeroMemory(packet,sizeof(*packet));packet->FragmentIndex=fi;packet->FragmentCount=1;
            if(fragment->Offset>fragment->Capacity)packet->Ignore=1;
            else {
                void *target=NetExtensionGetFragmentVirtualAddressOffset(fragment,&q->Address,fi);
                if(!target)packet->Ignore=1;
                else {
                    unsigned copied=bky_wifi_rx_80211(target,(unsigned)(fragment->Capacity-fragment->Offset),source);
                    if(!copied)packet->Ignore=1;
                    else {fragment->ValidLength=copied;packet->Layout.Layer2Type=NetPacketLayer2TypeIeee80211;
                        packet->Layout.Layer2HeaderLength=(UINT8)(source->header_bytes+8);c->RxHead++;}
                }
            }
            packets->BeginIndex=NetRingIncrementIndex(packets,at);fragments->BeginIndex=NetRingIncrementIndex(fragments,fi);
        }
        packets->NextIndex=packets->BeginIndex;fragments->NextIndex=fragments->BeginIndex;
    } else if(c->TxActive) {
        if(c->TxState==2) {
            for(unsigned n=0;n<c->TxCount;n++) {
                if(packets->BeginIndex!=c->TxPacket[n])break;
                if(!NT_SUCCESS(c->TxStatus))NetRingGetPacketAtIndex(packets,c->TxPacket[n])->Ignore=1;
                packets->BeginIndex=NetRingIncrementIndex(packets,c->TxPacket[n]);
                fragments->BeginIndex=c->TxFragmentEnd[n];
            }
            c->TxState=0;c->TxCount=0;
        }
        unsigned cursor=packets->BeginIndex,fragment_cursor=fragments->BeginIndex;
        while(!c->TxState && cursor!=packets->EndIndex && c->TxCount<BKY_WIFI_TX_BATCH) {
            unsigned at=cursor;NET_PACKET *packet=NetRingGetPacketAtIndex(packets,at);
            unsigned bytes=0,fi=packet->FragmentIndex;BOOLEAN valid=!packet->Ignore;
            if(packet->Layout.Layer2Type!=NetPacketLayer2TypeIeee80211)valid=FALSE;
            if(packet->FragmentCount!=1 || fi!=fragment_cursor || fragment_cursor==fragments->EndIndex)valid=FALSE;
            if(valid) {
                NET_FRAGMENT *f=NetRingGetFragmentAtIndex(fragments,fi);bytes=(unsigned)f->ValidLength;
                if(bytes<32 || bytes>BKY_WIFI_WLAN_MAX || f->Offset>f->Capacity || bytes>f->Capacity-f->Offset)valid=FALSE;
                else {
                    const void *source=NetExtensionGetFragmentVirtualAddressOffset(f,&q->Address,fi);
                    if(!source)valid=FALSE;
                    else {bytes=bky_wifi_tx_80211(c->TxData[c->TxCount].payload,source,bytes,c->Mac,c->TxPeer);if(!bytes)valid=FALSE;}
                }
            }
            if(!valid) {
                /* Finish the preceding valid batch before retiring a later
                 * rejected descriptor: OS completion order stays intact. */
                if(c->TxCount)break;
                packet->Ignore=1;c->DataDrops++;packets->BeginIndex=NetRingIncrementIndex(packets,at);
                /* NetAdapterCx negotiated a single fragment per packet. */
                if(fragments->BeginIndex!=fragments->EndIndex)fragments->BeginIndex=NetRingIncrementIndex(fragments,fragments->BeginIndex);
                cursor=packets->BeginIndex;fragment_cursor=fragments->BeginIndex;
                continue;
            }
            unsigned n=c->TxCount++;c->TxData[n].bytes=bytes;
            c->TxPacket[n]=at;c->TxFragmentEnd[n]=NetRingIncrementIndex(fragments,fi);
            cursor=NetRingIncrementIndex(packets,at);fragment_cursor=c->TxFragmentEnd[n];
        }
        if(!c->TxState && c->TxCount){c->TxState=1;c->TxGeneration=c->LinkGeneration;}
        packets->NextIndex=c->TxState?NetRingIncrementIndex(packets,c->TxPacket[c->TxCount-1]):packets->BeginIndex;
        fragments->NextIndex=c->TxState?c->TxFragmentEnd[c->TxCount-1]:fragments->BeginIndex;
    }
    WdfSpinLockRelease(c->Lock);ScheduleData(c);
}
void QueueStart(NETPACKETQUEUE queue)
{
    BKY_CX_QUEUE *q=CxQueue(queue);BKY_WIFI_CX *c=q->Owner;
    WdfSpinLockAcquire(c->Lock);if(q->Receive)c->RxActive=1;else c->TxActive=1;WdfSpinLockRelease(c->Lock);ScheduleData(c);
}
void QueueStop(NETPACKETQUEUE queue)
{
    BKY_CX_QUEUE *q=CxQueue(queue);BKY_WIFI_CX *c=q->Owner;
    WdfSpinLockAcquire(c->Lock);if(q->Receive)c->RxActive=0;else c->TxActive=0;WdfSpinLockRelease(c->Lock);
    /* All OS descriptors were copied into private mailboxes before work.
     * No worker dereferences a stopped queue or its packet/fragment memory. */
}
void Cancel(NETPACKETQUEUE queue)
{
    BKY_CX_QUEUE *q=CxQueue(queue);BKY_WIFI_CX *c=q->Owner;QueueStop(queue);
    NET_RING *p=NetRingCollectionGetPacketRing(q->Rings),*f=NetRingCollectionGetFragmentRing(q->Rings);
    for(unsigned at=p->BeginIndex;at!=p->EndIndex;at=NetRingIncrementIndex(p,at))NetRingGetPacketAtIndex(p,at)->Ignore=1;
    p->BeginIndex=p->NextIndex=p->EndIndex;f->BeginIndex=f->NextIndex=f->EndIndex;
    WdfSpinLockAcquire(c->Lock);if(!q->Receive)c->TxState=c->TxCount=0;WdfSpinLockRelease(c->Lock);
}
void Notification(NETPACKETQUEUE queue,BOOLEAN enabled)
{if(enabled)ScheduleData(CxQueue(queue)->Owner);}
NTSTATUS CreateTx(NETADAPTER adapter,NETTXQUEUE_INIT *init)
{
    BKY_WIFI_CX *c=CxAdapter(adapter)->Owner;WDF_OBJECT_ATTRIBUTES a;WDF_OBJECT_ATTRIBUTES_INIT_CONTEXT_TYPE(&a,BKY_CX_QUEUE);
    NET_PACKET_QUEUE_CONFIG config;NET_PACKET_QUEUE_CONFIG_INIT(&config,Advance,Notification,Cancel);config.EvtStart=QueueStart;config.EvtStop=QueueStop;
    NETPACKETQUEUE queue;NTSTATUS s=NetTxQueueCreate(init,&a,&config,&queue);if(!NT_SUCCESS(s))return s;
    BKY_CX_QUEUE *q=CxQueue(queue);q->Rings=NetTxQueueGetRingCollection(queue);q->Owner=c;c->Tx=queue;
    NET_EXTENSION_QUERY query;NET_EXTENSION_QUERY_INIT(&query,NET_FRAGMENT_EXTENSION_VIRTUAL_ADDRESS_NAME,1,NetExtensionTypeFragment);
    NetTxQueueGetExtension(queue,&query,&q->Address);return q->Address.Enabled?STATUS_SUCCESS:STATUS_NOT_SUPPORTED;
}
NTSTATUS CreateRx(NETADAPTER adapter,NETRXQUEUE_INIT *init)
{
    BKY_WIFI_CX *c=CxAdapter(adapter)->Owner;WDF_OBJECT_ATTRIBUTES a;WDF_OBJECT_ATTRIBUTES_INIT_CONTEXT_TYPE(&a,BKY_CX_QUEUE);
    NET_PACKET_QUEUE_CONFIG config;NET_PACKET_QUEUE_CONFIG_INIT(&config,Advance,Notification,Cancel);config.EvtStart=QueueStart;config.EvtStop=QueueStop;
    NETPACKETQUEUE queue;NTSTATUS s=NetRxQueueCreate(init,&a,&config,&queue);if(!NT_SUCCESS(s))return s;
    BKY_CX_QUEUE *q=CxQueue(queue);q->Rings=NetRxQueueGetRingCollection(queue);q->Owner=c;q->Receive=TRUE;c->Rx=queue;
    NET_EXTENSION_QUERY query;NET_EXTENSION_QUERY_INIT(&query,NET_FRAGMENT_EXTENSION_VIRTUAL_ADDRESS_NAME,1,NetExtensionTypeFragment);
    NetRxQueueGetExtension(queue,&query,&q->Address);return q->Address.Enabled?STATUS_SUCCESS:STATUS_NOT_SUPPORTED;
}
