#!/bin/sh
# Deploy the BBS relay (bbs_relay.py) on a small EC2 instance behind the site's CloudFront
# distribution at /bbs/*. Safe to run again: an existing instance gets the new code through SSM.
#
#   AWS_PROFILE=... DIST_ID=<cloudfront distribution id> tools/bbs-relay/deploy.sh
#
# Creates (if missing): an instance role with SSM access only, a security group that admits
# only CloudFront's origin-facing addresses on port 8080, a t4g.nano running the relay under
# systemd, an Elastic IP, and the /bbs/* behavior (no caching, all viewer headers forwarded so
# WebSocket upgrades and Origin reach the relay).
set -eu
: "${DIST_ID:?set DIST_ID to the CloudFront distribution id}"
REGION=${REGION:-us-west-2}
NAME=${NAME:-fujibench-bbs-relay}
TYPE=${TYPE:-t4g.nano}
PORT=8080
HERE=$(cd "$(dirname "$0")" && pwd)
TMP=$(mktemp -d)
trap 'rm -rf "$TMP"' EXIT
aws() { command aws --region "$REGION" "$@"; }

CODE_B64=$(base64 -w0 "$HERE/bbs_relay.py")
INSTALL="set -e
# 512 MB is not enough for dnf: give the box 1 GB of swap first.
if [ ! -f /swapfile ]; then
    dd if=/dev/zero of=/swapfile bs=1M count=1024 status=none
    chmod 600 /swapfile
    mkswap /swapfile >/dev/null
    echo '/swapfile none swap defaults 0 0' >> /etc/fstab
fi
swapon -a 2>/dev/null || true
dnf -y -q install python3-pip >/dev/null
pip3 install -q 'websockets>=14'
install -d /opt/bbs-relay
echo $CODE_B64 | base64 -d > /opt/bbs-relay/bbs_relay.py
cat > /etc/systemd/system/bbs-relay.service <<'UNIT'
[Unit]
Description=FujiNet BBS relay
After=network-online.target
[Service]
Environment=BBS_PORT=$PORT
ExecStart=/usr/bin/python3 /opt/bbs-relay/bbs_relay.py
DynamicUser=yes
Restart=always
RestartSec=2
NoNewPrivileges=yes
ProtectSystem=strict
ProtectHome=yes
PrivateTmp=yes
MemoryMax=200M
[Install]
WantedBy=multi-user.target
UNIT
systemctl daemon-reload
systemctl enable bbs-relay >/dev/null 2>&1
systemctl restart bbs-relay"

ID=$(aws ec2 describe-instances --filters "Name=tag:Name,Values=$NAME" \
    "Name=instance-state-name,Values=pending,running,stopped" \
    --query 'Reservations[0].Instances[0].InstanceId' --output text)

if [ "$ID" = "None" ]; then
    # Instance role: SSM only, for updates and a shell without SSH.
    if ! aws iam get-role --role-name "$NAME" >/dev/null 2>&1; then
        aws iam create-role --role-name "$NAME" --assume-role-policy-document \
            '{"Version":"2012-10-17","Statement":[{"Effect":"Allow","Principal":{"Service":"ec2.amazonaws.com"},"Action":"sts:AssumeRole"}]}' >/dev/null
        aws iam attach-role-policy --role-name "$NAME" \
            --policy-arn arn:aws:iam::aws:policy/AmazonSSMManagedInstanceCore
        aws iam create-instance-profile --instance-profile-name "$NAME" >/dev/null
        aws iam add-role-to-instance-profile --instance-profile-name "$NAME" --role-name "$NAME"
        sleep 15
    fi
    VPC=$(aws ec2 describe-vpcs --filters Name=isDefault,Values=true --query 'Vpcs[0].VpcId' --output text)
    SG=$(aws ec2 describe-security-groups --filters "Name=group-name,Values=$NAME" "Name=vpc-id,Values=$VPC" \
        --query 'SecurityGroups[0].GroupId' --output text)
    if [ "$SG" = "None" ]; then
        SG=$(aws ec2 create-security-group --group-name "$NAME" --vpc-id "$VPC" \
            --description "BBS relay: CloudFront origin-facing only" --query GroupId --output text)
        PL=$(aws ec2 describe-managed-prefix-lists \
            --filters Name=prefix-list-name,Values=com.amazonaws.global.cloudfront.origin-facing \
            --query 'PrefixLists[0].PrefixListId' --output text)
        aws ec2 authorize-security-group-ingress --group-id "$SG" --ip-permissions \
            "IpProtocol=tcp,FromPort=$PORT,ToPort=$PORT,PrefixListIds=[{PrefixListId=$PL}]" >/dev/null
    fi
    AMI=$(aws ssm get-parameter --name /aws/service/ami-amazon-linux-latest/al2023-ami-kernel-default-arm64 \
        --query Parameter.Value --output text)
    printf '#!/bin/sh\n%s\n' "$INSTALL" > "$TMP/user-data.sh"
    ID=$(aws ec2 run-instances --image-id "$AMI" --instance-type "$TYPE" \
        --security-group-ids "$SG" --iam-instance-profile "Name=$NAME" \
        --metadata-options HttpTokens=required \
        --block-device-mappings 'DeviceName=/dev/xvda,Ebs={VolumeSize=8,VolumeType=gp3,Encrypted=true}' \
        --tag-specifications "ResourceType=instance,Tags=[{Key=Name,Value=$NAME}]" \
        --user-data "file://$TMP/user-data.sh" --query 'Instances[0].InstanceId' --output text)
    aws ec2 wait instance-running --instance-ids "$ID"
    ALLOC=$(aws ec2 allocate-address --domain vpc \
        --tag-specifications "ResourceType=elastic-ip,Tags=[{Key=Name,Value=$NAME}]" \
        --query AllocationId --output text)
    aws ec2 associate-address --instance-id "$ID" --allocation-id "$ALLOC" >/dev/null
    sleep 5
else
    # Update the code on the running instance.
    printf '%s\n' "$INSTALL" > "$TMP/install.sh"
    python3 -c "import json,sys;print(json.dumps({'commands':[open(sys.argv[1]).read()]}))" "$TMP/install.sh" > "$TMP/params.json"
    CMD=$(aws ssm send-command --instance-ids "$ID" --document-name AWS-RunShellScript \
        --parameters "file://$TMP/params.json" --query Command.CommandId --output text)
    aws ssm wait command-executed --command-id "$CMD" --instance-id "$ID" || true
    aws ssm get-command-invocation --command-id "$CMD" --instance-id "$ID" --query Status --output text
fi
HOST=$(aws ec2 describe-instances --instance-ids "$ID" \
    --query 'Reservations[0].Instances[0].PublicDnsName' --output text)

# /bbs/* behavior on the distribution.
aws cloudfront get-distribution-config --id "$DIST_ID" > "$TMP/dist.json"
ETAG=$(python3 -c "import json;print(json.load(open('$TMP/dist.json'))['ETag'])")
python3 - "$TMP/dist.json" "$TMP/new.json" "$NAME" "$HOST" "$PORT" <<'PY'
import json, sys
src, dst, name, host, port = sys.argv[1:]
cfg = json.load(open(src))["DistributionConfig"]
origins = [o for o in cfg["Origins"]["Items"] if o["Id"] != name]
origins.append({
    "Id": name, "DomainName": host, "OriginPath": "", "OriginAccessControlId": "",
    "CustomHeaders": {"Quantity": 0},
    "CustomOriginConfig": {"HTTPPort": int(port), "HTTPSPort": 443, "OriginProtocolPolicy": "http-only",
                           "OriginSslProtocols": {"Quantity": 1, "Items": ["TLSv1.2"]},
                           "OriginReadTimeout": 60, "OriginKeepaliveTimeout": 5},
    "ConnectionAttempts": 3, "ConnectionTimeout": 10, "OriginShield": {"Enabled": False},
})
cfg["Origins"] = {"Quantity": len(origins), "Items": origins}
beh = [b for b in cfg.get("CacheBehaviors", {}).get("Items", []) if b["PathPattern"] != "/bbs/*"]
beh.append({
    "PathPattern": "/bbs/*", "TargetOriginId": name, "ViewerProtocolPolicy": "https-only",
    "AllowedMethods": {"Quantity": 2, "Items": ["GET", "HEAD"],
                       "CachedMethods": {"Quantity": 2, "Items": ["GET", "HEAD"]}},
    "Compress": False,
    "CachePolicyId": "4135ea2d-6df8-44a3-9df3-4b5a84be39ad",          # CachingDisabled
    "OriginRequestPolicyId": "216adef6-5c7f-47e4-b989-5492eafa07d3",  # AllViewer
    "SmoothStreaming": False, "FieldLevelEncryptionId": "",
    "LambdaFunctionAssociations": {"Quantity": 0}, "FunctionAssociations": {"Quantity": 0},
    "TrustedSigners": {"Enabled": False, "Quantity": 0}, "TrustedKeyGroups": {"Enabled": False, "Quantity": 0},
})
if "ResponseHeadersPolicyId" in cfg["DefaultCacheBehavior"]:
    beh[-1]["ResponseHeadersPolicyId"] = cfg["DefaultCacheBehavior"]["ResponseHeadersPolicyId"]
cfg["CacheBehaviors"] = {"Quantity": len(beh), "Items": beh}
json.dump(cfg, open(dst, "w"))
PY
aws cloudfront update-distribution --id "$DIST_ID" --if-match "$ETAG" \
    --distribution-config "file://$TMP/new.json" --query Distribution.Status --output text
echo "relay: instance $ID, /bbs/* on distribution $DIST_ID"
